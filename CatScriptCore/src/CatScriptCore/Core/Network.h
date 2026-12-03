#pragma once

#include "CatScriptCore/Asset/Prefab.h"
#include "CatScriptCore/Core/Application.h"
#include "CatScriptCore/InternalCalls/InternalCalls.h"
#include "CatScriptCore/Scene/Component/Object.h"
#include "CatScriptCore/Types/Vector.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>
#include <type_traits>
#include <vector>

namespace CatEngine {

// ---------------------------------------------------------------------------------------------
// What a message carries: values written one after another, read back in the same order.
//
//   NetworkWriter w;
//   w.Write(damage);            // any plain value: int, float, Vector3, a struct of them...
//   w.WriteString(playerName);
//   Network::SendToServer("Hit", w);
//
//   NetworkReader r = message.Read();
//   int damage = r.Read<int>();
//   std::string name = r.ReadString();
// ---------------------------------------------------------------------------------------------
class NetworkWriter {
public:
  template <typename T> NetworkWriter &Write(const T &value) {
    static_assert(std::is_trivially_copyable_v<T>, "Write plain values (WriteString for text)");
    const auto *p = reinterpret_cast<const uint8_t *>(&value);
    m_Data.insert(m_Data.end(), p, p + sizeof(T));
    return *this;
  }
  NetworkWriter &WriteString(const std::string &text) {
    Write<uint32_t>((uint32_t)text.size());
    m_Data.insert(m_Data.end(), text.begin(), text.end());
    return *this;
  }
  const uint8_t *Data() const { return m_Data.data(); }
  size_t Size() const { return m_Data.size(); }

private:
  std::vector<uint8_t> m_Data;
};

class NetworkReader {
public:
  NetworkReader(const uint8_t *data, size_t size) : m_Data(data), m_Size(size) {}
  // Past the end: a zero value, and Ok() is false from then on.
  template <typename T> T Read() {
    static_assert(std::is_trivially_copyable_v<T>, "Read plain values (ReadString for text)");
    T value{};
    if (m_Pos + sizeof(T) > m_Size) {
      m_Ok = false;
      m_Pos = m_Size;
      return value;
    }
    std::memcpy(&value, m_Data + m_Pos, sizeof(T));
    m_Pos += sizeof(T);
    return value;
  }
  std::string ReadString() {
    const uint32_t n = Read<uint32_t>();
    if (!m_Ok || m_Pos + n > m_Size) {
      m_Ok = false;
      m_Pos = m_Size;
      return {};
    }
    std::string text(reinterpret_cast<const char *>(m_Data + m_Pos), n);
    m_Pos += n;
    return text;
  }
  bool Ok() const { return m_Ok; }
  size_t Remaining() const { return m_Size - m_Pos; }

private:
  const uint8_t *m_Data;
  size_t m_Size, m_Pos = 0;
  bool m_Ok = true;
};

struct NetworkMessage {
  uint32_t Sender = 0; // the client that sent it (on the server); 0: the server
  std::string Name;
  std::vector<uint8_t> Data;
  NetworkReader Read() const { return NetworkReader(Data.data(), Data.size()); }
};

enum class NetworkEventType { Connected = 1, Disconnected = 2 };

struct NetworkEvent {
  NetworkEventType Type = NetworkEventType::Connected;
  uint32_t Client = 0; // on the server: whose connection; on a client: 0 (the server)
  std::string Reason;  // why a connection closed
};

// One frame of a player's input for a predicted object (see Network::SendInput).
struct NetworkInput {
  uint32_t Sender = 0;   // the client it came from
  uint64_t Object = 0;   // the object it moves (Object(input.Object))
  uint32_t Sequence = 0; // its number
  float DeltaTime = 0;   // the time it covers
  std::vector<uint8_t> Data;
  NetworkReader Read() const { return NetworkReader(Data.data(), Data.size()); }
};

// The server's state reached a predicted object this client drives: it's been put there; replay
// Pending (oldest first) to bring it back up to now.
struct NetworkCorrection {
  uint64_t Object = 0;
  uint32_t Acknowledged = 0; // the last input the server had moved it by
  std::vector<NetworkInput> Pending;
};

struct NetworkStats {
  int PingMs = 0;
  float InBytesPerSecond = 0.0f, OutBytesPerSecond = 0.0f;
  float Quality = 1.0f; // packets arriving, 0..1
  uint32_t Clients = 0; // server: connected clients
  uint32_t Objects = 0; // Network Objects in the scene
};

// ---------------------------------------------------------------------------------------------
// Multiplayer: one server, many clients. The server decides; clients send what their player
// does and show what the server sends.
//
//   void OnStart() override {
//     if (Network::IsServer()) ...            // (or Network::StartServer() here)
//   }
//   void OnUpdate(float) override {
//     NetworkEvent e;
//     while (Network::PollEvent(e))
//       if (Network::IsServer() && e.Type == NetworkEventType::Connected)
//         Network::Spawn(playerPrefab, Vector3(0, 0, 0), Vector3(0, 0, 0), e.Client);
//     NetworkMessage m;
//     while (Network::Receive(m)) ...
//   }
//
// Objects with a Network Object component stay the same on every peer: the server moves them
// (or, for owner-authority ones, the client that owns them) and the others follow, smoothed.
// Prefab instances the server makes while playing (Network::Spawn, or Scene::Instantiate of a
// prefab whose root is a Network Object) appear on every client and go when destroyed; a client
// leaving destroys the objects it owned.
//
// The game's command line can start it too: --server [--port N] [--max-clients N] [--tick-rate N],
// --server-config server.yaml (a dedicated server, headless), or --connect host[:port]; and
// --net-stats for the stats overlay. Before script API 14 every call does nothing (Offline).
// ---------------------------------------------------------------------------------------------
class Network {
public:
  enum class Mode { Offline = 0, Server = 1, Client = 2 };
  static constexpr uint16_t DefaultPort = 27015;
  static constexpr uint32_t ServerID = 0; // a message's sender / an object's owner: the server

  // ---- Starting and stopping ----
  static bool StartServer(uint16_t port = DefaultPort, uint32_t maxClients = 64) {
    return Network_StartServer && Network_StartServer(port, maxClients);
  }
  // "host", "host:port", "1.2.3.4:port". Connects in the background: wait for the Connected
  // event (or IsConnected).
  static bool Connect(const std::string &address) { return Network_Connect && Network_Connect(address.c_str()); }
  static void Stop() {
    if (Network_Stop)
      Network_Stop();
  }

  static Mode GetMode() { return Network_GetMode ? (Mode)Network_GetMode() : Mode::Offline; }
  static bool IsServer() { return GetMode() == Mode::Server; }
  static bool IsClient() { return GetMode() == Mode::Client; }
  static bool IsOffline() { return GetMode() == Mode::Offline; }
  // A client: connected (welcomed by the server). A server: listening.
  static bool IsConnected() { return Network_IsConnected && Network_IsConnected(); }
  // This client's ID (once connected); the server's is 0.
  static uint32_t GetLocalClientID() { return Network_GetLocalClientID ? Network_GetLocalClientID() : 0; }
  // The server's connected clients.
  static std::vector<uint32_t> GetClients() {
    std::vector<uint32_t> clients(64);
    if (!Network_GetClients)
      return {};
    int32_t n = Network_GetClients(clients.data(), (int32_t)clients.size());
    if (n > (int32_t)clients.size()) {
      clients.resize(n);
      n = Network_GetClients(clients.data(), n);
    }
    clients.resize(std::max(0, std::min<int32_t>(n, (int32_t)clients.size())));
    return clients;
  }
  // The server: closes a client's connection.
  static void Disconnect(uint32_t client) {
    if (Network_Disconnect)
      Network_Disconnect(client);
  }
  // Transform updates a second (the server's; default 30).
  static void SetTickRate(int ticksPerSecond) {
    if (Network_SetTickRate)
      Network_SetTickRate(ticksPerSecond);
  }
  static int GetTickRate() { return Network_GetTickRate ? Network_GetTickRate() : 30; }

  // ---- Events: connections opening and closing ----
  static bool PollEvent(NetworkEvent &out) {
    int32_t type = 0;
    uint32_t client = 0;
    const char *reason = nullptr;
    if (!Network_PollEvent || !Network_PollEvent(&type, &client, &reason))
      return false;
    out.Type = (NetworkEventType)type;
    out.Client = client;
    out.Reason = reason ? reason : "";
    return true;
  }

  // ---- Messages ----
  // Client: to the server. Server: to one client.
  static bool Send(uint32_t to, const std::string &name, const NetworkWriter &data, bool reliable = true) {
    return Network_Send && Network_Send(to, name.c_str(), data.Data(), (uint64_t)data.Size(), reliable);
  }
  static bool SendToServer(const std::string &name, const NetworkWriter &data, bool reliable = true) {
    return Send(ServerID, name, data, reliable);
  }
  // Server: to every client (but `except`, if not 0). Client: to the server.
  static bool SendToAll(const std::string &name, const NetworkWriter &data, bool reliable = true, uint32_t except = 0) {
    return Network_SendToAll && Network_SendToAll(name.c_str(), data.Data(), (uint64_t)data.Size(), reliable, except);
  }
  // The next message that arrived; false when there are none (read them all every frame).
  static bool Receive(NetworkMessage &out) {
    uint32_t sender = 0;
    const char *name = nullptr;
    const void *data = nullptr;
    uint64_t size = 0;
    if (!Network_Receive || !Network_Receive(&sender, &name, &data, &size))
      return false;
    out.Sender = sender;
    out.Name = name ? name : "";
    out.Data.assign((const uint8_t *)data, (const uint8_t *)data + size);
    return true;
  }

  // ---- Objects ----
  // The server: a prefab instance on every peer, owned by `owner` (0: the server). Its root
  // should have a Network Object component (one is added if it hasn't).
  static Object Spawn(const Prefab &prefab, Vector3 position, Vector3 rotation = Vector3(0, 0, 0), uint32_t owner = ServerID) {
    return Network_Spawn ? Object(Network_Spawn(prefab.GetAssetID(), &position, &rotation, owner)) : Object();
  }
  // The server: who owns an object (and its networked children).
  static void SetOwner(const Object &object, uint32_t owner) {
    if (Network_SetOwner)
      Network_SetOwner(object, owner);
  }
  static uint32_t GetOwner(const Object &object) { return Network_GetOwner ? Network_GetOwner(object) : 0; }
  // Whether this peer decides where the object is: the server for server-authority and predicted
  // objects, the owner for owner-authority ones (a player's avatar). Always true offline.
  static bool HasAuthority(const Object &object) { return !Network_HasAuthority || Network_HasAuthority(object); }
  // A client: take a Transferable object (Network Object, Owner authority: things players pick
  // up) while the server holds it, or give it back. It's yours at once (HasAuthority) unless the
  // server says someone else has it; given back, the server carries it on as it was moving (a
  // throw). (API 16)
  //   on grab:    Network::RequestOwnership(item);
  //   on release: Network::ReleaseOwnership(item);
  static bool RequestOwnership(const Object &object) { return !Network_RequestOwnership || Network_RequestOwnership(object, true); }
  static void ReleaseOwnership(const Object &object) {
    if (Network_RequestOwnership)
      Network_RequestOwnership(object, false);
  }
  // Whether this client owns it (the server: whether nobody else does).
  static bool IsOwner(const Object &object) { return GetOwner(object) == GetLocalClientID(); }
  // The object's ID on the server, the same on every peer (to name it in messages).
  static uint64_t GetNetworkID(const Object &object) { return Network_GetNetworkID ? Network_GetNetworkID(object) : (uint64_t)object; }
  // The object a network ID names here (empty if there's none).
  static Object FindByNetworkID(uint64_t networkID) {
    return Network_FindByNetworkID ? Object(Network_FindByNetworkID(networkID)) : Object();
  }

  // This peer's connection(s): a client's to the server; the server's to all its clients.
  // ---- Prediction: objects with Predicted authority (a player's own character) ----
  // The server moves the object from its owner's input; the owner moves it from the same input
  // at once and is corrected to the server's state. One Move function, run everywhere:
  //
  //   void Move(Object player, const MoveInput &input, float dt) { ... }   // the game's own
  //
  //   void OnUpdate(float dt) override {
  //     if (Network::IsControlling(player)) {        // (the owner; anyone offline)
  //       MoveInput input = ReadControllers();
  //       NetworkWriter w; w.Write(input);
  //       Network::SendInput(player, w, dt);
  //       Move(player, input, dt);
  //     }
  //     NetworkInput in;                               // (the server: the clients' input)
  //     while (Network::ReceiveInput(in))
  //       Move(Object(in.Object), in.Read().Read<MoveInput>(), in.DeltaTime);
  //     NetworkCorrection c;                           // (the owner: the server's state arrived)
  //     while (Network::PollCorrection(c))
  //       for (const NetworkInput &p : c.Pending)
  //         Move(Object(c.Object), p.Read().Read<MoveInput>(), p.DeltaTime);
  //   }
  //
  // Lost packets lose nothing (inputs are sent again until the server has them); the server
  // takes only the owner's input, and no more input time than real time. (API 16)
  static constexpr size_t MaxInputBytes = 256;
  static bool IsControlling(const Object &object) { return !Network_IsControlling || Network_IsControlling(object); }
  static bool SendInput(const Object &object, const NetworkWriter &input, float deltaTime) {
    return Network_SendInput ? Network_SendInput(object, input.Data(), (uint64_t)input.Size(), deltaTime) : true;
  }
  static bool ReceiveInput(NetworkInput &out) {
    uint64_t size = 0;
    const void *data = nullptr;
    if (!Network_ReceiveInput || !Network_ReceiveInput(&out.Sender, &out.Object, &out.Sequence, &out.DeltaTime, &data, &size))
      return false;
    out.Data.assign((const uint8_t *)data, (const uint8_t *)data + size);
    return true;
  }
  static bool PollCorrection(NetworkCorrection &out) {
    int32_t pending = 0;
    if (!Network_PollCorrection || !Network_PollCorrection(&out.Object, &out.Acknowledged, &pending))
      return false;
    out.Pending.clear();
    for (int32_t i = 0; i < pending; ++i) {
      NetworkInput in;
      uint64_t size = 0;
      const void *data = nullptr;
      if (!Network_GetCorrectionInput(i, &in.Sequence, &in.DeltaTime, &data, &size))
        break;
      in.Sender = GetLocalClientID();
      in.Object = out.Object;
      in.Data.assign((const uint8_t *)data, (const uint8_t *)data + size);
      out.Pending.push_back(std::move(in));
    }
    return true;
  }

  static NetworkStats GetStats() {
    float values[6] = {0, 0, 0, 1, 0, 0};
    if (Network_GetStats)
      Network_GetStats(values);
    return StatsFrom(values);
  }
  // The server: one client's connection (API 15).
  static NetworkStats GetClientStats(uint32_t client) {
    float values[6] = {0, 0, 0, 1, 0, 0};
    if (Network_GetClientStats)
      Network_GetClientStats(client, values);
    return StatsFrom(values);
  }
  // A corner of the screen with the mode, ping, bandwidth and packet loss (a headless server
  // logs it every few seconds instead). The player's --net-stats shows it too. (API 15)
  static void SetStatsOverlay(bool visible) {
    if (Network_SetStatsOverlay)
      Network_SetStatsOverlay(visible);
  }
  static bool IsStatsOverlayVisible() { return Network_IsStatsOverlayVisible && Network_IsStatsOverlayVisible(); }

  // ---- Server-only and client-only code ----
  // Run a block only where it belongs; offline (a single-player test in the editor) counts as
  // both, so the game still works without a server.
  //   if (Network::RunsServerCode()) { /* spawn enemies, award loot */ }
  //   if (Network::RunsClientCode()) { /* UI, sound, effects */ }
  static bool RunsServerCode() { return !IsClient(); }
  static bool RunsClientCode() { return !IsServer() || !Application::IsHeadless(); }

private:
  static NetworkStats StatsFrom(const float *values) {
    NetworkStats stats;
    stats.PingMs = (int)values[0];
    stats.InBytesPerSecond = values[1];
    stats.OutBytesPerSecond = values[2];
    stats.Quality = values[3];
    stats.Clients = (uint32_t)values[4];
    stats.Objects = (uint32_t)values[5];
    return stats;
  }
};

} // namespace CatEngine
