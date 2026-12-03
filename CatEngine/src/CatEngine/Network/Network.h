#pragma once

#include "CatEngine/AssetManager/Asset.h"
#include "CatEngine/Core/UUID.h"
#include "CatEngine/Network/NetworkTransport.h"

#include <glm/glm.hpp>

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace CatEngine {

class Scene;

// ---------------------------------------------------------------------------------------------
// Multiplayer: one server, many clients, over UDP (Valve's GameNetworkingSockets: encrypted,
// reliable and unreliable messages).
//
// The server decides. It runs the game; clients send it what their players do and show what it
// sends back. What the network keeps the same everywhere:
//
//   - Network Objects (NetworkObjectComponent): their transforms, sent by whoever has authority
//     over them (the server, or the client that owns them) at the tick rate, and smoothed on the
//     other side. Objects saved in the scene are matched by ID (every peer plays the same scene);
//     prefabs instantiated on the server while playing appear on every client (Network::Spawn,
//     or any instantiate of a prefab whose root is a Network Object), and go when destroyed.
//   - Messages: named bytes, from scripts, reliable or not (Network::Send...; Network::Receive).
//
// Started by scripts, or by the player's command line. The editor stops it when Play stops.
//
//   CatRuntime Game.catproj --server [--port 27015] [--max-clients 64] [--tick-rate 30]
//   CatRuntime Game.catproj --server-config server.yaml     (a dedicated server: ServerConfig)
//   CatRuntime Game.catproj --connect host[:port]
//   (any of them) --net-stats: the stats overlay (DrawStatsOverlay)
//   (any of them) --headless: no window (a server config's Headless, true unless it says not)
//
// Testing on one machine: $CATENGINE_NET_FAKE_LAG_MS and $CATENGINE_NET_FAKE_LOSS (percent) delay
// or drop what this process sends.
//
// Servers are self-hosted: run one on your own machine or host and clients connect to its address.
// What carries the bytes is a NetworkTransport (GameNetworkingSockets unless SetTransportFactory
// says otherwise).
// ---------------------------------------------------------------------------------------------
class Network {
public:
  enum class Mode { Offline = 0, Server, Client };
  static constexpr uint16_t kDefaultPort = 27015;
  static constexpr uint32_t kServer = 0; // the server's client ID (a message's sender, an owner)

  // A dedicated server's settings, kept in a YAML file (Port, MaxClients, TickRate, Scene).
  struct ServerConfig {
    uint16_t Port = kDefaultPort;
    uint32_t MaxClients = 64;
    int TickRate = 30;
    std::string Scene; // the scene it plays (a name in the project); empty: the start scene
    bool Headless = true; // no window (a player started with this config)
    // Where the game keeps its data (databases, saves) while serving, relative to the config
    // file; empty: the usual data folder (GetDataPath).
    std::string DataFolder;
  };
  static bool LoadServerConfig(const std::filesystem::path &path, ServerConfig &out);
  static bool SaveServerConfig(const std::filesystem::path &path, const ServerConfig &config);

  // ---- Starting and stopping ----
  static bool StartServer(uint16_t port = kDefaultPort, uint32_t maxClients = 64);
  static bool StartServer(const ServerConfig &config);
  // "host", "host:port", "1.2.3.4:port" or "[::1]:port". Connecting happens in the background:
  // see IsConnected and the Connected event.
  static bool Connect(const std::string &address);
  static void Stop();

  // The transport new sessions run on (while offline). Empty: GameNetworkingSockets.
  static void SetTransportFactory(NetworkTransportFactory factory);
  static const char *GetTransportName(); // ("" before the first session)

  static Mode GetMode();
  static bool IsServer() { return GetMode() == Mode::Server; }
  static bool IsClient() { return GetMode() == Mode::Client; }
  // A client: connected to its server. A server: listening.
  static bool IsConnected();
  // A client's ID (from the server, once connected; 0 before); the server's is 0.
  static uint32_t GetLocalClientID();
  // The server's connected clients.
  static std::vector<uint32_t> GetClients();
  static void Disconnect(uint32_t client); // (server: closes a client's connection)

  // Updates a second the server sends objects' transforms (and owners send theirs). Default 30.
  static void SetTickRate(int ticksPerSecond);
  static int GetTickRate();

  // ---- Events (connections) ----
  enum class EventType { Connected = 1, Disconnected = 2 };
  struct Event {
    EventType Type = EventType::Connected;
    uint32_t Client = 0; // server: whose; client: 0 (the server)
    std::string Reason;  // why a connection closed
  };
  // The next event since the last call; false when there are none.
  static bool PollEvent(Event &out);

  // ---- Messages ----
  struct Message {
    uint32_t Sender = 0; // the client that sent it (on the server); 0: the server
    std::string Name;
    std::vector<uint8_t> Data;
  };
  // Client: to the server (`to` ignored). Server: to one client.
  static bool Send(uint32_t to, const std::string &name, const void *data, size_t size, bool reliable = true);
  // Server: to every client (but `except`, if not 0). Client: to the server.
  static bool SendToAll(const std::string &name, const void *data, size_t size, bool reliable = true, uint32_t except = 0);
  // The next message received; false when there are none.
  static bool Receive(Message &out);

  // ---- Objects ----
  // Server: instantiates a prefab whose root is a Network Object, everywhere, owned by `owner`.
  // Returns its ID on the server (0 if it couldn't).
  static UUID Spawn(AssetHandle prefab, const glm::vec3 &position, const glm::vec3 &rotation = glm::vec3(0.0f),
                    uint32_t owner = kServer);
  // Server: who owns an object (and its networked children) now.
  static void SetOwner(UUID object, uint32_t owner);
  static uint32_t GetOwner(UUID object);
  // Whether this peer decides where the object is: the server for server-authority and predicted
  // objects, its owner for owner-authority ones. True for everything when offline. (A predicted
  // object's owner moves it too, ahead of the server: IsControlling.)
  static bool HasAuthority(UUID object);
  // A client: take a Transferable object (Network Object, Owner authority) while the server
  // holds it, or give it back. It's this client's at once (HasAuthority) unless the server says
  // someone else has it; given back, the server carries it on as it was moving (a throw). On the
  // server both hand it back to the server. False if it can't be asked for.
  static bool RequestOwnership(UUID object);
  static void ReleaseOwnership(UUID object);
  // The object's ID on the server (a client's copy of a spawned object has an ID of its own).
  static UUID GetNetworkID(UUID object);
  // The object a network ID names on this peer (0 if there's none).
  static UUID FindByNetworkID(UUID networkID);

  // ---- Prediction: objects with Predicted authority (a player's own body or character) ----
  // The peer whose input drives the object (its owner; the server for one it owns; anyone
  // offline) sends that input and moves the object from it at once; the server moves it from the
  // same input, and the owner is corrected to the server's result, replaying what the server
  // hadn't had yet. Movement is the game's: the same script code runs it everywhere.
  //
  //   Owner:   if (Network::IsControlling(obj)) { write the input; SendInput(obj, input, dt); Move(obj, input, dt); }
  //   Server:  while (ReceiveInput(in)) Move(in.Object, in's input, in.DeltaTime);
  //   Owner:   while (PollCorrection(c)) for (each of c.Pending) Move(c.Object, its input, its DeltaTime);
  //
  // Inputs are numbered and sent again until the server has them (a lost packet loses nothing).
  // The server takes no more input time than real time passes (a client can't run faster), and
  // only the owner's input for an object.
  struct Input {
    uint32_t Sender = 0;   // the client it came from
    UUID Object = 0;       // the object it moves (this peer's ID for it)
    uint32_t Sequence = 0; // its number (1, 2, 3...)
    float DeltaTime = 0;   // the time it covers
    std::vector<uint8_t> Data;
  };
  struct Correction {
    UUID Object = 0;           // placed where the server has it
    uint32_t Acknowledged = 0; // the last input the server moved it by
    std::vector<Input> Pending; // the inputs since then, oldest first: replay them
  };
  static constexpr size_t kMaxInputBytes = 256;
  static bool IsControlling(UUID object);
  // The owner: one frame's input (sent at once). True offline or on the server's own objects
  // (nothing to send: move it).
  static bool SendInput(UUID object, const void *data, size_t size, float deltaTime);
  // The server: the next input from a client, in order for each object.
  static bool ReceiveInput(Input &out);
  // The owner: an object the server's state just corrected (once a frame at most per object).
  static bool PollCorrection(Correction &out);

  // ---- How it's going ----
  struct Stats {
    int PingMs = 0;              // client: to the server; server: the clients' average
    float InBytesPerSecond = 0;  // all connections
    float OutBytesPerSecond = 0;
    float Quality = 1.0f;        // packets arriving, 0..1 (worst connection)
    uint32_t Clients = 0;        // server: connected clients
    uint32_t Objects = 0;        // Network Objects in the scene
  };
  static Stats GetStats();
  // The server: one client's connection (zeros if it isn't connected).
  static Stats GetClientStats(uint32_t client);

  // The stats overlay: a corner of the game's window with the mode, ping, bandwidth, packet loss
  // and (server) each client's. Shown by scripts or the player's --net-stats. A player with no
  // window (a dedicated server) writes the same to its log every few seconds instead.
  static void SetStatsOverlay(bool visible);
  static bool IsStatsOverlayVisible();
  static void DrawStatsOverlay(); // (the player's ImGui frame; nothing when hidden)

  // ---- The engine's (Scene::OnUpdateRuntime, OnRuntimeStart/Stop) ----
  static void OnSceneStart(Scene &scene);
  static void OnSceneStop(Scene &scene);
  // Before the scene's scripts and physics: what arrived (spawns, owners, messages).
  static void BeginFrame(Scene &scene);
  // After them, before transforms are worked out: remote objects placed (smoothed); this tick's
  // transforms sent.
  static void EndFrame(Scene &scene);
  // The command line: what it asks for (a server, with its config file read; or a connection),
  // then started. A player reads it before choosing its first scene (a config's Scene).
  struct LaunchRequest {
    bool Server = false;
    ServerConfig Config;
    std::filesystem::path ConfigPath;
    bool ConfigLoaded = false;
    std::string Connect; // the address to connect to
    bool StatsOverlay = false; // --net-stats
    bool Headless = false;     // --headless, or a server config that says so
  };
  static LaunchRequest ParseCommandLine(int argc, char **argv);
  static void Start(const LaunchRequest &request);
  static void StartFromCommandLine(int argc, char **argv);
  static void Shutdown(); // (the app closing)
};

} // namespace CatEngine
