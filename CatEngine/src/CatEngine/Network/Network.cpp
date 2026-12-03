#include "cepch.h" // IWYU pragma: keep
#include "Network.h"

#include "CatEngine/Core/Application.h"
#include "CatEngine/Physics/Physics.h"
#include "CatEngine/Scene/Components/Components.h"
#include "CatEngine/Scene/Entity.h"
#include "CatEngine/Scene/Scene.h"

#define GLM_ENABLE_EXPERIMENTAL
#include <glm/gtc/quaternion.hpp>

#include <steam/isteamnetworkingutils.h>
#include <steam/steamnetworkingsockets.h>

#include <chrono>
#include <cmath>
#include <cstring>
#include <deque>
#include <map>
#include <unordered_map>
#include <unordered_set>

#ifndef _WIN32
#include <netdb.h>
#include <sys/socket.h>
#endif

namespace CatEngine {

namespace {

// ---- The wire ----
// Every message starts with one of these. Engine messages and scripts' share the connection.
enum class Msg : uint8_t {
  Welcome = 1,        // S->C: your client ID, the tick rate
  Spawn = 2,          // S->C: a prefab instance (its ID, owner, transform, networked children)
  Despawn = 3,        // S->C: an object (and its children) gone
  Snapshot = 4,       // S->C: transforms (unreliable)
  OwnerTransform = 5, // C->S: the transforms of objects the client owns (unreliable)
  Owner = 6,          // S->C: an object's owner changed
  User = 7,           // both ways: a script's message
};

constexpr double kInterpolationTicks = 3.0;  // clients show objects this many ticks behind
constexpr double kResendAfterChange = 0.5;   // seconds an object keeps being sent after it stops
constexpr double kFullRefresh = 1.0;         // every object sent at least this often (seconds)
constexpr size_t kMaxUnreliableBytes = 1100; // one packet's worth: a lost one loses only itself
constexpr size_t kMaxQueued = 4096;          // messages and events kept for scripts that don't read them

class Writer {
public:
  explicit Writer(Msg type) { U8((uint8_t)type); }
  void U8(uint8_t v) { m_Data.push_back(v); }
  void U16(uint16_t v) { Raw(&v, 2); }
  void U32(uint32_t v) { Raw(&v, 4); }
  void U64(uint64_t v) { Raw(&v, 8); }
  void F32(float v) { Raw(&v, 4); }
  void F64(double v) { Raw(&v, 8); }
  void Vec3(const glm::vec3 &v) { F32(v.x), F32(v.y), F32(v.z); }
  // A rotation in 8 bytes: each part of the unit quaternion as 16 bits.
  void Quat(glm::quat q) {
    q = glm::normalize(q);
    if (q.w < 0.0f)
      q = -q; // (the same rotation; keeps w positive)
    for (float c : {q.x, q.y, q.z, q.w})
      U16((uint16_t)(int16_t)std::lround(glm::clamp(c, -1.0f, 1.0f) * 32767.0f));
  }
  void String(const std::string &s) {
    U16((uint16_t)std::min<size_t>(s.size(), 0xFFFF));
    Raw(s.data(), std::min<size_t>(s.size(), 0xFFFF));
  }
  void Raw(const void *data, size_t size) {
    const auto *p = (const uint8_t *)data;
    m_Data.insert(m_Data.end(), p, p + size);
  }
  const std::vector<uint8_t> &Data() const { return m_Data; }
  size_t Size() const { return m_Data.size(); }

private:
  std::vector<uint8_t> m_Data;
};

// Reads what Writer wrote; past the end it reads zeros and Ok() turns false.
class Reader {
public:
  Reader(const void *data, size_t size) : m_Data((const uint8_t *)data), m_Size(size) {}
  uint8_t U8() { uint8_t v = 0; Raw(&v, 1); return v; }
  uint16_t U16() { uint16_t v = 0; Raw(&v, 2); return v; }
  uint32_t U32() { uint32_t v = 0; Raw(&v, 4); return v; }
  uint64_t U64() { uint64_t v = 0; Raw(&v, 8); return v; }
  float F32() { float v = 0; Raw(&v, 4); return v; }
  double F64() { double v = 0; Raw(&v, 8); return v; }
  glm::vec3 Vec3() { glm::vec3 v; v.x = F32(); v.y = F32(); v.z = F32(); return v; }
  glm::quat Quat() {
    float c[4];
    for (float &x : c)
      x = (float)(int16_t)U16() / 32767.0f;
    return glm::normalize(glm::quat(c[3], c[0], c[1], c[2]));
  }
  std::string String() {
    const uint16_t n = U16();
    if (n > Left()) { m_Ok = false; m_Pos = m_Size; return {}; }
    std::string s((const char *)m_Data + m_Pos, n);
    m_Pos += n;
    return s;
  }
  void Raw(void *out, size_t n) {
    if (n > Left()) { m_Ok = false; std::memset(out, 0, n); m_Pos = m_Size; return; }
    std::memcpy(out, m_Data + m_Pos, n);
    m_Pos += n;
  }
  size_t Left() const { return m_Size - m_Pos; }
  const uint8_t *Here() const { return m_Data + m_Pos; }
  bool Ok() const { return m_Ok; }

private:
  const uint8_t *m_Data;
  size_t m_Size, m_Pos = 0;
  bool m_Ok = true;
};

double Now() {
  static const auto start = std::chrono::steady_clock::now();
  return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
}

struct Pose {
  glm::vec3 Position{0.0f};
  glm::quat Rotation{1.0f, 0.0f, 0.0f, 0.0f};
  glm::vec3 Scale{1.0f};
};

struct Sample {
  double Time = 0.0; // the server's clock
  Pose Value;
  bool HasScale = false;
};

// A prefab instance the server made while playing, as clients are told about it.
struct SpawnedObject {
  AssetHandle Prefab = 0;
  std::vector<std::pair<uint64_t, std::string>> Children; // networked children: ID, path under the root
};

struct State {
  bool Initialized = false;
  Network::Mode Mode = Network::Mode::Offline;
  ISteamNetworkingSockets *Sockets = nullptr;
  int TickRate = 30;
  double NextTick = 0.0;
  Scene *Context = nullptr; // the scene playing

  // Server
  HSteamListenSocket Listen = k_HSteamListenSocket_Invalid;
  HSteamNetPollGroup Group = k_HSteamNetPollGroup_Invalid;
  uint32_t MaxClients = 64;
  uint32_t NextClientID = 1;
  std::map<uint32_t, HSteamNetConnection> Clients;            // connected (welcomed)
  std::unordered_map<HSteamNetConnection, uint32_t> ClientOf; // every accepted connection
  std::unordered_set<uint64_t> SceneObjects;                  // Network Objects the scene started with
  std::unordered_set<uint64_t> Known;                         // objects the clients know about
  std::unordered_map<uint64_t, SpawnedObject> Spawned;        // by root ID
  struct Sent { Pose Value; double Changed = -1e9; };
  std::unordered_map<uint64_t, Sent> LastSent;
  double LastFull = -1e9;
  bool FullNext = false;
  std::unordered_set<uint64_t> WarnedUnspawnable;

  // Client
  HSteamNetConnection Server = k_HSteamNetConnection_Invalid;
  bool Connected = false; // (welcomed)
  uint32_t LocalID = 0;
  std::unordered_map<uint64_t, uint64_t> LocalOf;  // server's ID -> this client's entity
  std::unordered_map<uint64_t, uint64_t> NetworkOf; // this client's entity -> server's ID
  std::unordered_map<uint64_t, std::vector<uint64_t>> SpawnedChildren; // spawned root (server ID) -> children (server IDs)
  std::unordered_map<uint64_t, std::deque<Sample>> Samples; // by server ID
  double ClockOffset = 0.0; // the server's clock minus ours
  bool HaveClock = false;

  std::deque<Network::Event> Events;
  std::deque<Network::Message> Messages;
};

State s;

void Queue(Network::Event e) {
  if (s.Events.size() >= kMaxQueued)
    s.Events.pop_front();
  s.Events.push_back(std::move(e));
}

void SendRaw(HSteamNetConnection conn, const std::vector<uint8_t> &data, bool reliable) {
  if (conn == k_HSteamNetConnection_Invalid || !s.Sockets)
    return;
  s.Sockets->SendMessageToConnection(conn, data.data(), (uint32_t)data.size(),
                                     reliable ? k_nSteamNetworkingSend_Reliable : k_nSteamNetworkingSend_UnreliableNoNagle,
                                     nullptr);
}

void SendToClients(const std::vector<uint8_t> &data, bool reliable, uint32_t except = 0) {
  for (auto &[id, conn] : s.Clients)
    if (id != except)
      SendRaw(conn, data, reliable);
}

void DebugOutput(ESteamNetworkingSocketsDebugOutputType type, const char *message) {
  if (type <= k_ESteamNetworkingSocketsDebugOutputType_Error)
    CE_CLI_ERROR("Network: {}", message);
  else if (type == k_ESteamNetworkingSocketsDebugOutputType_Warning)
    CE_CLI_WARN("Network: {}", message);
}

bool Init() {
  if (s.Initialized)
    return true;
  SteamDatagramErrMsg error;
  if (!GameNetworkingSockets_Init(nullptr, error)) {
    CE_CLI_ERROR("Network: couldn't start: {}", error);
    return false;
  }
  SteamNetworkingUtils()->SetDebugOutputFunction(k_ESteamNetworkingSocketsDebugOutputType_Warning, DebugOutput);
  s.Sockets = SteamNetworkingSockets();
  s.Initialized = true;
  return true;
}

// ---- Objects ----

Entity FindLocal(uint64_t networkID) {
  if (!s.Context)
    return {};
  if (s.Mode == Network::Mode::Client) {
    auto it = s.LocalOf.find(networkID);
    // Objects saved in the scene have the same ID everywhere.
    return s.Context->GetEntityByUUID(it != s.LocalOf.end() ? UUID(it->second) : UUID(networkID));
  }
  return s.Context->GetEntityByUUID(networkID);
}

uint64_t NetworkIDOf(Entity e) {
  const uint64_t local = e.GetUUID();
  if (s.Mode == Network::Mode::Client)
    if (auto it = s.NetworkOf.find(local); it != s.NetworkOf.end())
      return it->second;
  return local;
}

Pose PoseOf(Entity e) {
  const auto &t = e.GetComponent<TransformComponent>();
  return {t.LocalPosition, glm::quat(t.LocalRotation), t.LocalScale};
}

void Place(Entity e, const Pose &pose, bool scale) {
  auto &t = e.GetComponent<TransformComponent>();
  t.LocalPosition = pose.Position;
  t.LocalRotation = glm::eulerAngles(pose.Rotation);
  if (scale)
    t.LocalScale = pose.Scale;
  // A body the network moves doesn't carry its own speed on between updates.
  if (e.HasComponent<Rigidbody3DComponent>() || e.HasComponent<Rigidbody2DComponent>())
    Physics::Get().SetVelocity(e, glm::vec3(0.0f), glm::vec3(0.0f));
}

bool Differs(const Pose &a, const Pose &b) {
  return glm::any(glm::greaterThan(glm::abs(a.Position - b.Position), glm::vec3(1e-4f))) ||
         std::abs(glm::dot(a.Rotation, b.Rotation)) < 0.999999f ||
         glm::any(glm::greaterThan(glm::abs(a.Scale - b.Scale), glm::vec3(1e-4f)));
}

// "Body/Head": an entity's path under `root`, by names (what FindDescendantByPath reads).
std::string PathUnder(Scene &scene, Entity root, Entity e) {
  std::string path;
  for (Entity at = e; at && at.GetUUID() != root.GetUUID();) {
    path = path.empty() ? at.GetName() : at.GetName() + "/" + path;
    const UUID parent = at.GetComponent<RelationshipComponent>().Parent;
    at = parent ? scene.GetEntityByUUID(parent) : Entity{};
  }
  return path;
}

void CollectNetworkedChildren(Scene &scene, Entity root, Entity at, std::vector<std::pair<uint64_t, std::string>> &out) {
  for (UUID child : at.GetComponent<RelationshipComponent>().Children) {
    Entity e = scene.GetEntityByUUID(child);
    if (!e)
      continue;
    if (e.HasComponent<NetworkObjectComponent>())
      out.emplace_back((uint64_t)child, PathUnder(scene, root, e));
    CollectNetworkedChildren(scene, root, e, out);
  }
}

std::vector<uint8_t> SpawnMessage(Scene &scene, uint64_t rootID, const SpawnedObject &spawned) {
  Entity root = scene.GetEntityByUUID(rootID);
  Writer w(Msg::Spawn);
  w.U64(rootID);
  w.U64(spawned.Prefab);
  w.U32(root.GetComponent<NetworkObjectComponent>().Owner);
  const auto &t = root.GetComponent<TransformComponent>();
  w.Vec3(t.LocalPosition);
  w.Vec3(t.LocalRotation);
  w.Vec3(t.LocalScale);
  w.U16((uint16_t)spawned.Children.size());
  for (auto &[id, path] : spawned.Children) {
    w.U64(id);
    w.String(path);
  }
  return w.Data();
}

// The server: objects made or destroyed since the last tick, told to the clients.
void ServerTrackObjects(Scene &scene) {
  std::unordered_set<uint64_t> alive;
  auto view = scene.GetAllComponentsWith<NetworkObjectComponent>();
  for (auto handle : view) {
    Entity e{handle, &scene};
    const uint64_t id = e.GetUUID();
    if (scene.IsBeingDeleted(id))
      continue;
    alive.insert(id);
  }
  // New ones: a prefab instance's root (with its networked children) is spawned on the clients.
  for (uint64_t id : alive) {
    if (s.Known.contains(id))
      continue;
    if (s.SceneObjects.contains(id)) {
      s.Known.insert(id);
      continue;
    }
    Entity e = scene.GetEntityByUUID(id);
    // Its prefab instance's root (itself, or the nearest parent with a prefab link).
    Entity root = e;
    while (root && !root.HasComponent<PrefabLinkComponent>()) {
      const UUID parent = root.GetComponent<RelationshipComponent>().Parent;
      root = parent ? scene.GetEntityByUUID(parent) : Entity{};
    }
    if (!root || !root.HasComponent<NetworkObjectComponent>()) {
      if (s.WarnedUnspawnable.insert(id).second)
        CE_CLI_WARN("Network: '{}' was made while playing but isn't the root of a prefab instance with a Network Object: "
                    "clients can't make it",
                    e.GetName());
      s.Known.insert(id);
      continue;
    }
    const uint64_t rootID = root.GetUUID();
    if (s.Known.contains(rootID))
      continue; // (a child of a spawned object, added to it later: not followed)
    SpawnedObject spawned;
    spawned.Prefab = root.GetComponent<PrefabLinkComponent>().PrefabID;
    CollectNetworkedChildren(scene, root, root, spawned.Children);
    const uint32_t owner = root.GetComponent<NetworkObjectComponent>().Owner;
    s.Known.insert(rootID);
    for (auto &[child, path] : spawned.Children) {
      s.Known.insert(child);
      if (Entity c = scene.GetEntityByUUID(child))
        c.GetComponent<NetworkObjectComponent>().Owner = owner;
    }
    SendToClients(SpawnMessage(scene, rootID, spawned), true);
    s.Spawned[rootID] = std::move(spawned);
  }
  // Gone ones.
  for (auto it = s.Known.begin(); it != s.Known.end();) {
    if (alive.contains(*it)) {
      ++it;
      continue;
    }
    const uint64_t id = *it;
    Writer w(Msg::Despawn);
    w.U64(id);
    SendToClients(w.Data(), true);
    s.Spawned.erase(id);
    s.LastSent.erase(id);
    it = s.Known.erase(it);
  }
}

struct Entry {
  uint64_t ID;
  uint32_t Owner; // owner-authority objects aren't sent back to their owner
  bool OwnerAuthority;
  bool Scale;
  Pose Value;
};

void WriteEntry(Writer &w, const Entry &e) {
  w.U64(e.ID);
  w.U8(e.Scale ? 1 : 0);
  w.Vec3(e.Value.Position);
  w.Quat(e.Value.Rotation);
  if (e.Scale)
    w.Vec3(e.Value.Scale);
}

void ServerSendSnapshots(Scene &scene) {
  const double now = Now();
  const bool full = s.FullNext || now - s.LastFull >= kFullRefresh;
  if (full) {
    s.LastFull = now;
    s.FullNext = false;
  }
  std::vector<Entry> entries;
  auto view = scene.GetAllComponentsWith<NetworkObjectComponent>();
  for (auto handle : view) {
    Entity e{handle, &scene};
    const auto &n = e.GetComponent<NetworkObjectComponent>();
    const uint64_t id = e.GetUUID();
    if (!n.SyncTransform || !s.Known.contains(id))
      continue;
    const Pose pose = PoseOf(e);
    auto &sent = s.LastSent[id];
    if (Differs(pose, sent.Value)) {
      sent.Value = pose;
      sent.Changed = now;
    }
    if (full || now - sent.Changed < kResendAfterChange)
      entries.push_back({id, n.Owner, n.Authority == NetworkAuthority::Owner, n.SyncScale, pose});
  }
  if (entries.empty())
    return;
  for (auto &[client, conn] : s.Clients) {
    Writer w(Msg::Snapshot);
    auto start = [&] {
      w = Writer(Msg::Snapshot);
      w.F64(now);
    };
    start();
    for (const Entry &e : entries) {
      if (e.OwnerAuthority && e.Owner == client)
        continue;
      WriteEntry(w, e);
      if (w.Size() >= kMaxUnreliableBytes) {
        SendRaw(conn, w.Data(), false);
        start();
      }
    }
    if (w.Size() > 9)
      SendRaw(conn, w.Data(), false);
  }
}

void ClientSendOwned(Scene &scene) {
  Writer w(Msg::OwnerTransform);
  bool any = false;
  auto view = scene.GetAllComponentsWith<NetworkObjectComponent>();
  for (auto handle : view) {
    Entity e{handle, &scene};
    const auto &n = e.GetComponent<NetworkObjectComponent>();
    if (!n.SyncTransform || n.Authority != NetworkAuthority::Owner || n.Owner != s.LocalID)
      continue;
    WriteEntry(w, {NetworkIDOf(e), n.Owner, true, n.SyncScale, PoseOf(e)});
    any = true;
    if (w.Size() >= kMaxUnreliableBytes) {
      SendRaw(s.Server, w.Data(), false);
      w = Writer(Msg::OwnerTransform);
      any = false;
    }
  }
  if (any)
    SendRaw(s.Server, w.Data(), false);
}

// Clients: remote objects shown where they were a few ticks ago, between the updates either side.
void ClientPlaceRemote(Scene &scene) {
  if (!s.HaveClock)
    return;
  const double renderTime = Now() + s.ClockOffset - kInterpolationTicks / std::max(1, s.TickRate);
  for (auto &[id, samples] : s.Samples) {
    if (samples.empty())
      continue;
    Entity e = FindLocal(id);
    if (!e || !e.HasComponent<NetworkObjectComponent>())
      continue;
    const auto &n = e.GetComponent<NetworkObjectComponent>();
    if (!n.SyncTransform || (n.Authority == NetworkAuthority::Owner && n.Owner == s.LocalID))
      continue; // (ours: we move it)
    while (samples.size() > 2 && samples[1].Time <= renderTime)
      samples.pop_front();
    const Sample &a = samples.front();
    Pose pose = a.Value;
    bool scale = a.HasScale;
    if (!n.Interpolate || renderTime >= samples.back().Time) {
      pose = samples.back().Value;
      scale = samples.back().HasScale;
    } else if (samples.size() >= 2 && renderTime > a.Time) {
      const Sample &b = samples[1];
      const float f = (float)glm::clamp((renderTime - a.Time) / std::max(1e-6, b.Time - a.Time), 0.0, 1.0);
      pose.Position = glm::mix(a.Value.Position, b.Value.Position, f);
      pose.Rotation = glm::slerp(a.Value.Rotation, b.Value.Rotation, f);
      pose.Scale = glm::mix(a.Value.Scale, b.Value.Scale, f);
      scale = a.HasScale && b.HasScale;
    }
    Place(e, pose, scale);
  }
}

void ClientForget(uint64_t networkID) {
  if (auto it = s.LocalOf.find(networkID); it != s.LocalOf.end()) {
    s.NetworkOf.erase(it->second);
    s.LocalOf.erase(it);
  }
  s.Samples.erase(networkID);
}

void ClearObjects() {
  s.Known.clear();
  s.Spawned.clear();
  s.LastSent.clear();
  s.WarnedUnspawnable.clear();
  s.LocalOf.clear();
  s.NetworkOf.clear();
  s.SpawnedChildren.clear();
  s.Samples.clear();
}

void SetOwnerOf(Entity e, uint32_t owner) {
  if (e && e.HasComponent<NetworkObjectComponent>())
    e.GetComponent<NetworkObjectComponent>().Owner = owner;
}

// ---- What arrives ----

void HandleClientMessage(Scene *scene, const uint8_t *data, size_t size) {
  Reader r(data, size);
  switch ((Msg)r.U8()) {
  case Msg::Welcome: {
    s.LocalID = r.U32();
    s.TickRate = std::max(1, (int)r.U16());
    s.Connected = true;
    CE_CLI_INFO("Network: connected as client {}", s.LocalID);
    Queue({Network::EventType::Connected, 0, {}});
    break;
  }
  case Msg::Spawn: {
    const uint64_t id = r.U64();
    const AssetHandle prefab = r.U64();
    const uint32_t owner = r.U32();
    Pose pose;
    pose.Position = r.Vec3();
    const glm::vec3 euler = r.Vec3();
    pose.Scale = r.Vec3();
    std::vector<std::pair<uint64_t, std::string>> children(r.U16());
    for (auto &[child, path] : children) {
      child = r.U64();
      path = r.String();
    }
    if (!r.Ok() || !scene || s.LocalOf.contains(id))
      break;
    Entity e = scene->InstantiatePrefab(prefab);
    if (!e) {
      CE_CLI_WARN("Network: the server spawned prefab {}, which this game doesn't have", (uint64_t)prefab);
      break;
    }
    auto &t = e.GetComponent<TransformComponent>();
    t.LocalPosition = pose.Position;
    t.LocalRotation = euler;
    t.LocalScale = pose.Scale;
    s.LocalOf[id] = e.GetUUID();
    s.NetworkOf[e.GetUUID()] = id;
    if (!e.HasComponent<NetworkObjectComponent>()) // (Network::Spawn of a prefab without one)
      e.AddComponent<NetworkObjectComponent>();
    SetOwnerOf(e, owner);
    auto &mine = s.SpawnedChildren[id];
    for (auto &[child, path] : children) {
      Entity c = scene->FindDescendantByPath(e, path);
      if (!c)
        continue;
      s.LocalOf[child] = c.GetUUID();
      s.NetworkOf[c.GetUUID()] = child;
      SetOwnerOf(c, owner);
      mine.push_back(child);
    }
    break;
  }
  case Msg::Despawn: {
    const uint64_t id = r.U64();
    if (!r.Ok() || !scene)
      break;
    if (Entity e = FindLocal(id))
      scene->DeleteEntity(e);
    if (auto it = s.SpawnedChildren.find(id); it != s.SpawnedChildren.end()) {
      for (uint64_t child : it->second)
        ClientForget(child);
      s.SpawnedChildren.erase(it);
    }
    ClientForget(id);
    break;
  }
  case Msg::Snapshot: {
    const double serverTime = r.F64();
    // The server's clock, as far as we can tell: offsets from the fastest packets win.
    const double offset = serverTime - Now();
    if (!s.HaveClock) {
      s.ClockOffset = offset;
      s.HaveClock = true;
    } else {
      s.ClockOffset += (offset - s.ClockOffset) * (offset > s.ClockOffset ? 0.5 : 0.02);
    }
    while (r.Left() > 0) {
      const uint64_t id = r.U64();
      Sample sample;
      sample.Time = serverTime;
      sample.HasScale = r.U8() & 1;
      sample.Value.Position = r.Vec3();
      sample.Value.Rotation = r.Quat();
      if (sample.HasScale)
        sample.Value.Scale = r.Vec3();
      if (!r.Ok())
        break;
      auto &samples = s.Samples[id];
      if (!samples.empty() && samples.back().Time >= serverTime)
        continue; // (late: a newer one is here)
      samples.push_back(sample);
      if (samples.size() > 32)
        samples.pop_front();
    }
    break;
  }
  case Msg::Owner: {
    const uint64_t id = r.U64();
    const uint32_t owner = r.U32();
    if (r.Ok())
      SetOwnerOf(FindLocal(id), owner);
    break;
  }
  case Msg::User: {
    Network::Message m;
    m.Sender = Network::kServer;
    m.Name = r.String();
    if (!r.Ok())
      break;
    m.Data.assign(r.Here(), r.Here() + r.Left());
    if (s.Messages.size() >= kMaxQueued)
      s.Messages.pop_front();
    s.Messages.push_back(std::move(m));
    break;
  }
  default:
    break;
  }
}

void HandleServerMessage(Scene *scene, uint32_t client, const uint8_t *data, size_t size) {
  Reader r(data, size);
  switch ((Msg)r.U8()) {
  case Msg::OwnerTransform: {
    while (r.Left() > 0) {
      const uint64_t id = r.U64();
      const bool scale = r.U8() & 1;
      Pose pose;
      pose.Position = r.Vec3();
      pose.Rotation = r.Quat();
      if (scale)
        pose.Scale = r.Vec3();
      if (!r.Ok() || !scene)
        break;
      Entity e = scene->GetEntityByUUID(id);
      if (!e || !e.HasComponent<NetworkObjectComponent>())
        continue;
      const auto &n = e.GetComponent<NetworkObjectComponent>();
      // Only an object's owner moves it, and only if it's an owner-authority object.
      if (n.Authority != NetworkAuthority::Owner || n.Owner != client)
        continue;
      Place(e, pose, scale && n.SyncScale);
    }
    break;
  }
  case Msg::User: {
    Network::Message m;
    m.Sender = client;
    m.Name = r.String();
    if (!r.Ok())
      break;
    m.Data.assign(r.Here(), r.Here() + r.Left());
    if (s.Messages.size() >= kMaxQueued)
      s.Messages.pop_front();
    s.Messages.push_back(std::move(m));
    break;
  }
  default:
    break; // (clients don't send anything else)
  }
}

void Welcome(uint32_t client, HSteamNetConnection conn) {
  Writer w(Msg::Welcome);
  w.U32(client);
  w.U16((uint16_t)s.TickRate);
  SendRaw(conn, w.Data(), true);
  if (!s.Context)
    return;
  // What's there already: spawned objects, and owners of the scene's own.
  for (auto &[id, spawned] : s.Spawned)
    if (s.Context->GetEntityByUUID(id))
      SendRaw(conn, SpawnMessage(*s.Context, id, spawned), true);
  auto view = s.Context->GetAllComponentsWith<NetworkObjectComponent>();
  for (auto handle : view) {
    Entity e{handle, s.Context};
    const uint32_t owner = e.GetComponent<NetworkObjectComponent>().Owner;
    if (owner != 0 && s.SceneObjects.contains(e.GetUUID())) {
      Writer o(Msg::Owner);
      o.U64(e.GetUUID());
      o.U32(owner);
      SendRaw(conn, o.Data(), true);
    }
  }
  s.FullNext = true;
}

// A client gone: what it owned goes with it (spawned objects destroyed; the scene's own go back
// to the server).
void ServerClientLeft(uint32_t client) {
  if (!s.Context)
    return;
  std::vector<Entity> destroy;
  auto view = s.Context->GetAllComponentsWith<NetworkObjectComponent>();
  for (auto handle : view) {
    Entity e{handle, s.Context};
    auto &n = e.GetComponent<NetworkObjectComponent>();
    if (n.Owner != client)
      continue;
    if (s.Spawned.contains(e.GetUUID()))
      destroy.push_back(e);
    else
      Network::SetOwner(e.GetUUID(), Network::kServer);
  }
  for (Entity e : destroy)
    s.Context->DeleteEntity(e);
}

void OnConnectionStatusChanged(SteamNetConnectionStatusChangedCallback_t *info) {
  const auto state = info->m_info.m_eState;
  const HSteamNetConnection conn = info->m_hConn;
  if (s.Mode == Network::Mode::Server) {
    switch (state) {
    case k_ESteamNetworkingConnectionState_Connecting: {
      if (s.ClientOf.size() >= s.MaxClients) {
        s.Sockets->CloseConnection(conn, k_ESteamNetConnectionEnd_App_Min + 1, "The server is full", false);
        return;
      }
      if (s.Sockets->AcceptConnection(conn) != k_EResultOK) {
        s.Sockets->CloseConnection(conn, 0, nullptr, false);
        return;
      }
      s.Sockets->SetConnectionPollGroup(conn, s.Group);
      s.ClientOf[conn] = s.NextClientID++;
      break;
    }
    case k_ESteamNetworkingConnectionState_Connected: {
      auto it = s.ClientOf.find(conn);
      if (it == s.ClientOf.end())
        return;
      s.Clients[it->second] = conn;
      CE_CLI_INFO("Network: client {} connected ({})", it->second, info->m_info.m_szConnectionDescription);
      Welcome(it->second, conn);
      Queue({Network::EventType::Connected, it->second, {}});
      break;
    }
    case k_ESteamNetworkingConnectionState_ClosedByPeer:
    case k_ESteamNetworkingConnectionState_ProblemDetectedLocally: {
      auto it = s.ClientOf.find(conn);
      if (it != s.ClientOf.end()) {
        const uint32_t client = it->second;
        const bool welcomed = s.Clients.erase(client) > 0;
        s.ClientOf.erase(it);
        if (welcomed) {
          CE_CLI_INFO("Network: client {} left ({})", client, info->m_info.m_szEndDebug);
          Queue({Network::EventType::Disconnected, client, info->m_info.m_szEndDebug});
          ServerClientLeft(client);
        }
      }
      s.Sockets->CloseConnection(conn, 0, nullptr, false);
      break;
    }
    default:
      break;
    }
    return;
  }
  if (s.Mode == Network::Mode::Client && conn == s.Server) {
    if (state == k_ESteamNetworkingConnectionState_ClosedByPeer ||
        state == k_ESteamNetworkingConnectionState_ProblemDetectedLocally) {
      const std::string reason = info->m_info.m_szEndDebug;
      CE_CLI_WARN("Network: {} the server: {}", s.Connected ? "lost" : "couldn't reach", reason);
      s.Sockets->CloseConnection(conn, 0, nullptr, false);
      s.Server = k_HSteamNetConnection_Invalid;
      s.Connected = false;
      s.Mode = Network::Mode::Offline;
      ClearObjects();
      Queue({Network::EventType::Disconnected, 0, reason});
    }
  }
}

void ReceiveAll() {
  if (!s.Sockets)
    return;
  s.Sockets->RunCallbacks();
  SteamNetworkingMessage_t *messages[64];
  for (;;) {
    int count = 0;
    if (s.Mode == Network::Mode::Server && s.Group != k_HSteamNetPollGroup_Invalid)
      count = s.Sockets->ReceiveMessagesOnPollGroup(s.Group, messages, 64);
    else if (s.Mode == Network::Mode::Client && s.Server != k_HSteamNetConnection_Invalid)
      count = s.Sockets->ReceiveMessagesOnConnection(s.Server, messages, 64);
    if (count <= 0)
      break;
    for (int i = 0; i < count; ++i) {
      SteamNetworkingMessage_t *m = messages[i];
      if (s.Mode == Network::Mode::Server) {
        auto it = s.ClientOf.find(m->m_conn);
        if (it != s.ClientOf.end() && s.Clients.contains(it->second))
          HandleServerMessage(s.Context, it->second, (const uint8_t *)m->m_pData, m->m_cbSize);
      } else if (s.Mode == Network::Mode::Client) {
        HandleClientMessage(s.Context, (const uint8_t *)m->m_pData, m->m_cbSize);
      }
      m->Release();
    }
    if (count < 64)
      break;
  }
}

bool ParseAddress(const std::string &text, SteamNetworkingIPAddr &out) {
  out.Clear();
  if (out.ParseString(text.c_str())) {
    if (out.m_port == 0)
      out.m_port = Network::kDefaultPort;
    return true;
  }
  // A host name, maybe with a port.
  std::string host = text, port = std::to_string(Network::kDefaultPort);
  if (const size_t colon = text.rfind(':'); colon != std::string::npos && text.find(':') == colon) {
    host = text.substr(0, colon);
    port = text.substr(colon + 1);
  }
  if (out.ParseString(host.c_str())) { // (an address with the default port)
    out.m_port = (uint16_t)std::stoi(port);
    return true;
  }
#ifndef _WIN32
  addrinfo hints{}, *found = nullptr;
  hints.ai_family = AF_UNSPEC;
  hints.ai_socktype = SOCK_DGRAM;
  if (getaddrinfo(host.c_str(), port.c_str(), &hints, &found) != 0 || !found)
    return false;
  bool ok = false;
  for (addrinfo *a = found; a && !ok; a = a->ai_next) {
    if (a->ai_family == AF_INET) {
      const auto *in = (const sockaddr_in *)a->ai_addr;
      out.SetIPv4(ntohl(in->sin_addr.s_addr), ntohs(in->sin_port));
      ok = true;
    } else if (a->ai_family == AF_INET6) {
      const auto *in6 = (const sockaddr_in6 *)a->ai_addr;
      out.SetIPv6(in6->sin6_addr.s6_addr, ntohs(in6->sin6_port));
      ok = true;
    }
  }
  freeaddrinfo(found);
  return ok;
#else
  return false;
#endif
}

SteamNetworkingConfigValue_t StatusCallbackOption() {
  SteamNetworkingConfigValue_t option;
  option.SetPtr(k_ESteamNetworkingConfig_Callback_ConnectionStatusChanged, (void *)OnConnectionStatusChanged);
  return option;
}

} // namespace

// ---- Starting and stopping ----

bool Network::StartServer(uint16_t port, uint32_t maxClients) {
  if (s.Mode != Mode::Offline) {
    CE_CLI_WARN("Network: already {}: stop it first", s.Mode == Mode::Server ? "a server" : "a client");
    return false;
  }
  if (!Init())
    return false;
  SteamNetworkingIPAddr address;
  address.Clear();
  address.m_port = port;
  const SteamNetworkingConfigValue_t option = StatusCallbackOption();
  s.Mode = Mode::Server; // (before: callbacks can come at once)
  s.Listen = s.Sockets->CreateListenSocketIP(address, 1, &option);
  if (s.Listen == k_HSteamListenSocket_Invalid) {
    CE_CLI_ERROR("Network: couldn't listen on port {} (in use?)", port);
    s.Mode = Mode::Offline;
    return false;
  }
  s.Group = s.Sockets->CreatePollGroup();
  s.MaxClients = std::max(1u, maxClients);
  s.NextClientID = 1;
  s.FullNext = true;
  // What's in the scene now is everyone's already.
  s.Known.clear();
  if (s.Context)
    for (auto handle : s.Context->GetAllComponentsWith<NetworkObjectComponent>())
      s.SceneObjects.insert((uint64_t)Entity{handle, s.Context}.GetUUID());
  CE_CLI_INFO("Network: server listening on port {} (up to {} clients)", port, s.MaxClients);
  return true;
}

bool Network::Connect(const std::string &address) {
  if (s.Mode != Mode::Offline) {
    CE_CLI_WARN("Network: already {}: stop it first", s.Mode == Mode::Server ? "a server" : "a client");
    return false;
  }
  if (!Init())
    return false;
  SteamNetworkingIPAddr server;
  if (!ParseAddress(address, server)) {
    CE_CLI_ERROR("Network: can't find '{}'", address);
    return false;
  }
  const SteamNetworkingConfigValue_t option = StatusCallbackOption();
  s.Mode = Mode::Client;
  s.Connected = false;
  s.LocalID = 0;
  s.HaveClock = false;
  s.Server = s.Sockets->ConnectByIPAddress(server, 1, &option);
  if (s.Server == k_HSteamNetConnection_Invalid) {
    CE_CLI_ERROR("Network: couldn't connect to {}", address);
    s.Mode = Mode::Offline;
    return false;
  }
  char text[SteamNetworkingIPAddr::k_cchMaxString];
  server.ToString(text, sizeof(text), true);
  CE_CLI_INFO("Network: connecting to {}", text);
  return true;
}

void Network::Stop() {
  if (s.Mode == Mode::Offline || !s.Sockets)
    return;
  if (s.Mode == Mode::Server) {
    for (auto &[conn, client] : s.ClientOf)
      s.Sockets->CloseConnection(conn, 0, "The server stopped", true);
    s.Sockets->CloseListenSocket(s.Listen);
    s.Sockets->DestroyPollGroup(s.Group);
    s.Listen = k_HSteamListenSocket_Invalid;
    s.Group = k_HSteamNetPollGroup_Invalid;
    s.Clients.clear();
    s.ClientOf.clear();
    CE_CLI_INFO("Network: server stopped");
  } else {
    s.Sockets->CloseConnection(s.Server, 0, "Left", true);
    s.Server = k_HSteamNetConnection_Invalid;
    s.Connected = false;
    s.LocalID = 0;
    CE_CLI_INFO("Network: disconnected");
  }
  s.Mode = Mode::Offline;
  ClearObjects();
  s.SceneObjects.clear();
  s.Events.clear();
  s.Messages.clear();
}

void Network::Shutdown() {
  Stop();
  if (s.Initialized) {
    GameNetworkingSockets_Kill();
    s.Initialized = false;
    s.Sockets = nullptr;
  }
}

Network::Mode Network::GetMode() { return s.Mode; }
bool Network::IsConnected() { return s.Mode == Mode::Server || (s.Mode == Mode::Client && s.Connected); }
uint32_t Network::GetLocalClientID() { return s.Mode == Mode::Client ? s.LocalID : kServer; }

std::vector<uint32_t> Network::GetClients() {
  std::vector<uint32_t> out;
  for (auto &[id, conn] : s.Clients)
    out.push_back(id);
  return out;
}

void Network::Disconnect(uint32_t client) {
  if (s.Mode != Mode::Server)
    return;
  auto it = s.Clients.find(client);
  if (it == s.Clients.end())
    return;
  const HSteamNetConnection conn = it->second;
  s.Clients.erase(it);
  s.ClientOf.erase(conn);
  s.Sockets->CloseConnection(conn, 0, "Disconnected by the server", true);
  Queue({EventType::Disconnected, client, "Disconnected by the server"});
  ServerClientLeft(client);
}

void Network::SetTickRate(int ticksPerSecond) {
  if (s.Mode == Mode::Client)
    return; // (the server's)
  s.TickRate = std::clamp(ticksPerSecond, 1, 120);
}
int Network::GetTickRate() { return s.TickRate; }

bool Network::PollEvent(Event &out) {
  if (s.Events.empty())
    return false;
  out = std::move(s.Events.front());
  s.Events.pop_front();
  return true;
}

// ---- Messages ----

static std::vector<uint8_t> UserMessage(const std::string &name, const void *data, size_t size) {
  Writer w(Msg::User);
  w.String(name);
  if (data && size)
    w.Raw(data, size);
  return w.Data();
}

bool Network::Send(uint32_t to, const std::string &name, const void *data, size_t size, bool reliable) {
  if (s.Mode == Mode::Client) {
    if (!s.Connected)
      return false;
    SendRaw(s.Server, UserMessage(name, data, size), reliable);
    return true;
  }
  if (s.Mode == Mode::Server) {
    auto it = s.Clients.find(to);
    if (it == s.Clients.end())
      return false;
    SendRaw(it->second, UserMessage(name, data, size), reliable);
    return true;
  }
  return false;
}

bool Network::SendToAll(const std::string &name, const void *data, size_t size, bool reliable, uint32_t except) {
  if (s.Mode == Mode::Client)
    return Send(kServer, name, data, size, reliable);
  if (s.Mode != Mode::Server)
    return false;
  SendToClients(UserMessage(name, data, size), reliable, except);
  return true;
}

bool Network::Receive(Message &out) {
  if (s.Messages.empty())
    return false;
  out = std::move(s.Messages.front());
  s.Messages.pop_front();
  return true;
}

// ---- Objects ----

UUID Network::Spawn(AssetHandle prefab, const glm::vec3 &position, const glm::vec3 &rotation, uint32_t owner) {
  if (s.Mode == Mode::Client) {
    CE_CLI_WARN("Network::Spawn: only the server spawns objects");
    return 0;
  }
  if (!s.Context)
    return 0;
  Entity e = s.Context->InstantiatePrefab(prefab);
  if (!e)
    return 0;
  auto &t = e.GetComponent<TransformComponent>();
  t.LocalPosition = position;
  t.LocalRotation = rotation;
  if (!e.HasComponent<NetworkObjectComponent>())
    e.AddComponent<NetworkObjectComponent>(); // (clients add it too: see Msg::Spawn)
  e.GetComponent<NetworkObjectComponent>().Owner = owner;
  return e.GetUUID();
}

void Network::SetOwner(UUID object, uint32_t owner) {
  if (s.Mode == Mode::Client || !s.Context)
    return;
  Entity e = s.Context->GetEntityByUUID(object);
  if (!e || !e.HasComponent<NetworkObjectComponent>())
    return;
  std::vector<uint64_t> ids{(uint64_t)object};
  if (auto it = s.Spawned.find(object); it != s.Spawned.end())
    for (auto &[child, path] : it->second.Children)
      ids.push_back(child);
  for (uint64_t id : ids) {
    SetOwnerOf(s.Context->GetEntityByUUID(id), owner);
    if (s.Mode == Mode::Server && s.Known.contains(id)) {
      Writer w(Msg::Owner);
      w.U64(id);
      w.U32(owner);
      SendToClients(w.Data(), true);
    }
  }
}

uint32_t Network::GetOwner(UUID object) {
  if (!s.Context)
    return kServer;
  Entity e = s.Context->GetEntityByUUID(object);
  return e && e.HasComponent<NetworkObjectComponent>() ? e.GetComponent<NetworkObjectComponent>().Owner : kServer;
}

bool Network::HasAuthority(UUID object) {
  if (s.Mode == Mode::Offline || !s.Context)
    return true;
  Entity e = s.Context->GetEntityByUUID(object);
  if (!e || !e.HasComponent<NetworkObjectComponent>())
    return s.Mode == Mode::Server; // (not networked: the server's)
  const auto &n = e.GetComponent<NetworkObjectComponent>();
  if (s.Mode == Mode::Server)
    return n.Authority == NetworkAuthority::Server || n.Owner == kServer;
  return n.Authority == NetworkAuthority::Owner && n.Owner == s.LocalID && s.LocalID != 0;
}

UUID Network::GetNetworkID(UUID object) {
  if (s.Mode == Mode::Client)
    if (auto it = s.NetworkOf.find(object); it != s.NetworkOf.end())
      return it->second;
  return object;
}

UUID Network::FindByNetworkID(UUID networkID) {
  Entity e = FindLocal(networkID);
  return e ? e.GetUUID() : UUID(0);
}

Network::Stats Network::GetStats() {
  Stats stats;
  if (s.Context)
    for (auto handle : s.Context->GetAllComponentsWith<NetworkObjectComponent>()) {
      (void)handle;
      ++stats.Objects;
    }
  if (!s.Sockets)
    return stats;
  std::vector<HSteamNetConnection> conns;
  if (s.Mode == Mode::Client && s.Server != k_HSteamNetConnection_Invalid)
    conns.push_back(s.Server);
  for (auto &[id, conn] : s.Clients)
    conns.push_back(conn);
  stats.Clients = (uint32_t)s.Clients.size();
  int pings = 0;
  for (HSteamNetConnection conn : conns) {
    SteamNetConnectionRealTimeStatus_t status;
    if (s.Sockets->GetConnectionRealTimeStatus(conn, &status, 0, nullptr) != k_EResultOK)
      continue;
    pings += status.m_nPing;
    stats.InBytesPerSecond += status.m_flInBytesPerSec;
    stats.OutBytesPerSecond += status.m_flOutBytesPerSec;
    if (status.m_flConnectionQualityLocal >= 0.0f)
      stats.Quality = std::min(stats.Quality, status.m_flConnectionQualityLocal);
  }
  if (!conns.empty())
    stats.PingMs = pings / (int)conns.size();
  return stats;
}

// ---- The engine's ----

void Network::OnSceneStart(Scene &scene) {
  s.Context = &scene;
  ClearObjects();
  s.SceneObjects.clear();
  for (auto handle : scene.GetAllComponentsWith<NetworkObjectComponent>()) {
    Entity e{handle, &scene};
    e.GetComponent<NetworkObjectComponent>().Owner = kServer;
    s.SceneObjects.insert((uint64_t)e.GetUUID());
  }
  s.FullNext = true;
}

void Network::OnSceneStop(Scene &scene) {
  if (s.Context != &scene)
    return;
  // The editor's Play ending ends the game's connections too; a game changing scene keeps them.
  if (Application::Get().IsEditor())
    Stop();
  ClearObjects();
  s.SceneObjects.clear();
  s.Context = nullptr;
}

void Network::BeginFrame(Scene &scene) {
  s.Context = &scene;
  if (s.Mode == Mode::Offline)
    return;
  ReceiveAll();
}

void Network::EndFrame(Scene &scene) {
  if (s.Mode == Mode::Offline)
    return;
  if (s.Mode == Mode::Client)
    ClientPlaceRemote(scene);
  const double now = Now();
  if (now < s.NextTick)
    return;
  const double interval = 1.0 / std::max(1, s.TickRate);
  s.NextTick = std::max(s.NextTick + interval, now); // (no burst of ticks after a stall)
  if (s.Mode == Mode::Server) {
    ServerTrackObjects(scene);
    ServerSendSnapshots(scene);
  } else if (s.Connected) {
    ClientSendOwned(scene);
  }
}

void Network::StartFromCommandLine(int argc, char **argv) {
  std::string connect;
  bool server = false;
  int port = kDefaultPort, maxClients = 64;
  for (int i = 1; i < argc; ++i) {
    const std::string_view arg = argv[i];
    const bool hasValue = i + 1 < argc;
    if (arg == "--server")
      server = true;
    else if (arg == "--port" && hasValue)
      port = std::atoi(argv[++i]);
    else if (arg == "--max-clients" && hasValue)
      maxClients = std::atoi(argv[++i]);
    else if (arg == "--connect" && hasValue)
      connect = argv[++i];
  }
  if (server)
    StartServer((uint16_t)port, (uint32_t)std::max(1, maxClients));
  else if (!connect.empty())
    Connect(connect);
}

} // namespace CatEngine
