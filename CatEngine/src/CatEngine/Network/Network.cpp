#include "cepch.h" // IWYU pragma: keep
#include "Network.h"
#include "NetworkTransport.h"

#include "CatEngine/Core/Application.h"
#include "CatEngine/Physics/Physics.h"
#include "CatEngine/Scene/Components/Components.h"
#include "CatEngine/Scene/Entity.h"
#include "CatEngine/Scene/Scene.h"

#include <imgui.h>
#include <yaml-cpp/yaml.h>

#define GLM_ENABLE_EXPERIMENTAL
#include <glm/gtc/quaternion.hpp>

#include <chrono>
#include <cmath>
#include <cstring>
#include <deque>
#include <fstream>
#include <map>
#include <unordered_map>
#include <unordered_set>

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
  Network::Mode Mode = Network::Mode::Offline;
  NetworkTransportFactory Factory; // (empty: the engine's, GameNetworkingSockets)
  Scope<NetworkTransport> Transport;
  int TickRate = 30;
  double NextTick = 0.0;
  Scene *Context = nullptr; // the scene playing
  using Connection = NetworkTransport::Connection;

  // Server
  uint32_t MaxClients = 64;
  uint32_t NextClientID = 1;
  std::map<uint32_t, Connection> Clients;            // connected (welcomed)
  std::unordered_map<Connection, uint32_t> ClientOf; // every accepted connection
  std::unordered_set<uint64_t> SceneObjects;         // Network Objects the scene started with
  std::unordered_set<uint64_t> Known;                // objects the clients know about
  std::unordered_map<uint64_t, SpawnedObject> Spawned; // by root ID
  struct Sent { Pose Value; double Changed = -1e9; };
  std::unordered_map<uint64_t, Sent> LastSent;
  double LastFull = -1e9;
  bool FullNext = false;
  std::unordered_set<uint64_t> WarnedUnspawnable;

  // Client
  Connection Server = NetworkTransport::kNone;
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

  bool StatsOverlay = false;
  double NextStatsLog = 0.0;
};

State s;

void Queue(Network::Event e) {
  if (s.Events.size() >= kMaxQueued)
    s.Events.pop_front();
  s.Events.push_back(std::move(e));
}

void SendRaw(State::Connection conn, const std::vector<uint8_t> &data, bool reliable) {
  if (conn == NetworkTransport::kNone || !s.Transport)
    return;
  s.Transport->Send(conn, data.data(), data.size(), reliable);
}

void SendToClients(const std::vector<uint8_t> &data, bool reliable, uint32_t except = 0) {
  for (auto &[id, conn] : s.Clients)
    if (id != except)
      SendRaw(conn, data, reliable);
}

// The transport, made the first time it's needed (and kept: closing connections linger).
bool EnsureTransport() {
  if (s.Transport)
    return true;
  s.Transport = s.Factory ? s.Factory() : CreateGameNetworkingSocketsTransport();
  if (!s.Transport)
    CE_CLI_ERROR("Network: no transport to run on");
  return s.Transport != nullptr;
}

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

void Welcome(uint32_t client, State::Connection conn) {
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

void HandleEvent(const NetworkTransport::Event &e) {
  using Type = NetworkTransport::EventType;
  if (s.Mode == Network::Mode::Server) {
    switch (e.Type) {
    case Type::Incoming:
      if (s.ClientOf.size() >= s.MaxClients) {
        s.Transport->Close(e.Conn, "The server is full", false);
        return;
      }
      if (!s.Transport->Accept(e.Conn)) {
        s.Transport->Close(e.Conn, {}, false);
        return;
      }
      s.ClientOf[e.Conn] = s.NextClientID++;
      break;
    case Type::Connected: {
      auto it = s.ClientOf.find(e.Conn);
      if (it == s.ClientOf.end())
        return;
      s.Clients[it->second] = e.Conn;
      CE_CLI_INFO("Network: client {} connected ({})", it->second, e.Description);
      Welcome(it->second, e.Conn);
      Queue({Network::EventType::Connected, it->second, {}});
      break;
    }
    case Type::Closed: {
      auto it = s.ClientOf.find(e.Conn);
      if (it == s.ClientOf.end())
        return;
      const uint32_t client = it->second;
      const bool welcomed = s.Clients.erase(client) > 0;
      s.ClientOf.erase(it);
      if (welcomed) {
        CE_CLI_INFO("Network: client {} left ({})", client, e.Reason);
        Queue({Network::EventType::Disconnected, client, e.Reason});
        ServerClientLeft(client);
      }
      break;
    }
    }
    return;
  }
  if (s.Mode == Network::Mode::Client && e.Conn == s.Server && e.Type == Type::Closed) {
    CE_CLI_WARN("Network: {} the server: {}", s.Connected ? "lost" : "couldn't reach", e.Reason);
    s.Server = NetworkTransport::kNone;
    s.Connected = false;
    s.Mode = Network::Mode::Offline;
    ClearObjects();
    Queue({Network::EventType::Disconnected, 0, e.Reason});
  }
}

void HandleMessage(State::Connection conn, const uint8_t *data, size_t size) {
  if (s.Mode == Network::Mode::Server) {
    auto it = s.ClientOf.find(conn);
    if (it != s.ClientOf.end() && s.Clients.contains(it->second))
      HandleServerMessage(s.Context, it->second, data, size);
  } else if (s.Mode == Network::Mode::Client && conn == s.Server) {
    HandleClientMessage(s.Context, data, size);
  }
}

void ReceiveAll() {
  if (s.Transport)
    s.Transport->Poll(HandleEvent, HandleMessage);
}

} // namespace

// ---- Starting and stopping ----

bool Network::StartServer(uint16_t port, uint32_t maxClients) {
  if (s.Mode != Mode::Offline) {
    CE_CLI_WARN("Network: already {}: stop it first", s.Mode == Mode::Server ? "a server" : "a client");
    return false;
  }
  if (!EnsureTransport())
    return false;
  s.Mode = Mode::Server;
  if (!s.Transport->Listen(port)) {
    CE_CLI_ERROR("Network: couldn't listen on port {} (in use?)", port);
    s.Mode = Mode::Offline;
    return false;
  }
  s.MaxClients = std::max(1u, maxClients);
  s.NextClientID = 1;
  s.FullNext = true;
  s.Known.clear();
  CE_CLI_INFO("Network: server listening on port {} (up to {} clients, {} ticks a second, {})", port, s.MaxClients,
              s.TickRate, s.Transport->GetName());
  return true;
}

bool Network::StartServer(const ServerConfig &config) {
  if (s.Mode == Mode::Offline)
    SetTickRate(config.TickRate);
  return StartServer(config.Port, config.MaxClients);
}

bool Network::Connect(const std::string &address) {
  if (s.Mode != Mode::Offline) {
    CE_CLI_WARN("Network: already {}: stop it first", s.Mode == Mode::Server ? "a server" : "a client");
    return false;
  }
  if (!EnsureTransport())
    return false;
  s.Mode = Mode::Client;
  s.Connected = false;
  s.LocalID = 0;
  s.HaveClock = false;
  s.Server = s.Transport->Connect(address, kDefaultPort);
  if (s.Server == NetworkTransport::kNone) {
    CE_CLI_ERROR("Network: can't reach '{}' (unknown address?)", address);
    s.Mode = Mode::Offline;
    return false;
  }
  CE_CLI_INFO("Network: connecting to {}", address);
  return true;
}

void Network::Stop() {
  if (s.Mode == Mode::Offline || !s.Transport)
    return;
  if (s.Mode == Mode::Server) {
    for (auto &[conn, client] : s.ClientOf)
      s.Transport->Close(conn, "The server stopped", true);
    s.Transport->StopListening();
    s.Clients.clear();
    s.ClientOf.clear();
    CE_CLI_INFO("Network: server stopped");
  } else {
    s.Transport->Close(s.Server, "Left", true);
    s.Server = NetworkTransport::kNone;
    s.Connected = false;
    s.LocalID = 0;
    CE_CLI_INFO("Network: disconnected");
  }
  s.Mode = Mode::Offline;
  ClearObjects();
  s.Events.clear();
  s.Messages.clear();
}

void Network::Shutdown() {
  Stop();
  s.Transport.reset();
}

void Network::SetTransportFactory(NetworkTransportFactory factory) {
  if (s.Mode != Mode::Offline) {
    CE_CLI_WARN("Network: stop it before changing its transport");
    return;
  }
  s.Factory = std::move(factory);
  s.Transport.reset(); // (the next start makes the new one)
}

const char *Network::GetTransportName() { return s.Transport ? s.Transport->GetName() : ""; }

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
  const State::Connection conn = it->second;
  s.Clients.erase(it);
  s.ClientOf.erase(conn);
  s.Transport->Close(conn, "Disconnected by the server", true);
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
  if (!s.Transport)
    return stats;
  std::vector<State::Connection> conns;
  if (s.Mode == Mode::Client && s.Server != NetworkTransport::kNone)
    conns.push_back(s.Server);
  for (auto &[id, conn] : s.Clients)
    conns.push_back(conn);
  stats.Clients = (uint32_t)s.Clients.size();
  int pings = 0;
  for (State::Connection conn : conns) {
    const NetworkTransport::ConnectionStats c = s.Transport->GetStats(conn);
    pings += c.PingMs;
    stats.InBytesPerSecond += c.InBytesPerSecond;
    stats.OutBytesPerSecond += c.OutBytesPerSecond;
    if (c.Quality >= 0.0f)
      stats.Quality = std::min(stats.Quality, c.Quality);
  }
  if (!conns.empty())
    stats.PingMs = pings / (int)conns.size();
  return stats;
}

Network::Stats Network::GetClientStats(uint32_t client) {
  Stats stats;
  auto it = s.Clients.find(client);
  if (it == s.Clients.end() || !s.Transport)
    return stats;
  const NetworkTransport::ConnectionStats c = s.Transport->GetStats(it->second);
  stats.PingMs = c.PingMs;
  stats.InBytesPerSecond = c.InBytesPerSecond;
  stats.OutBytesPerSecond = c.OutBytesPerSecond;
  stats.Quality = c.Quality >= 0.0f ? c.Quality : 1.0f;
  stats.Clients = 1;
  return stats;
}

void Network::SetStatsOverlay(bool visible) { s.StatsOverlay = visible; }
bool Network::IsStatsOverlayVisible() { return s.StatsOverlay; }

static std::string Rate(float bytesPerSecond) {
  char text[32];
  if (bytesPerSecond >= 1024.0f * 1024.0f)
    std::snprintf(text, sizeof(text), "%.2f MB/s", bytesPerSecond / (1024.0f * 1024.0f));
  else
    std::snprintf(text, sizeof(text), "%.1f KB/s", bytesPerSecond / 1024.0f);
  return text;
}

static const char *ModeText() {
  switch (s.Mode) {
  case Network::Mode::Server: return "Server";
  case Network::Mode::Client: return s.Connected ? "Client" : "Client (connecting)";
  default: return "Offline";
  }
}

void Network::DrawStatsOverlay() {
  if (!s.StatsOverlay || !ImGui::GetCurrentContext())
    return;
  const Stats stats = GetStats();
  ImGuiViewport *viewport = ImGui::GetMainViewport();
  ImGui::SetNextWindowPos(ImVec2(viewport->WorkPos.x + 10.0f, viewport->WorkPos.y + 10.0f), ImGuiCond_Always);
  ImGui::SetNextWindowBgAlpha(0.6f);
  const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoSavedSettings |
                                 ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoInputs;
  if (ImGui::Begin("##NetworkStats", nullptr, flags)) {
    ImGui::Text("Network: %s", ModeText());
    if (s.Mode == Mode::Client && s.Connected)
      ImGui::Text("Client %u", s.LocalID);
    if (s.Mode != Mode::Offline) {
      ImGui::Text("Ping: %d ms", stats.PingMs);
      ImGui::Text("In: %s   Out: %s", Rate(stats.InBytesPerSecond).c_str(), Rate(stats.OutBytesPerSecond).c_str());
      ImGui::Text("Packet loss: %.1f%%", (1.0f - stats.Quality) * 100.0f);
      ImGui::Text("Tick rate: %d/s   Objects: %u", s.TickRate, stats.Objects);
    }
    if (s.Mode == Mode::Server) {
      ImGui::Text("Clients: %u / %u", stats.Clients, s.MaxClients);
      for (auto &[id, conn] : s.Clients) {
        const Stats c = GetClientStats(id);
        ImGui::Text("  %u: %d ms, %.1f%% loss, out %s", id, c.PingMs, (1.0f - c.Quality) * 100.0f, Rate(c.OutBytesPerSecond).c_str());
      }
    }
  }
  ImGui::End();
}

// (No window to draw on: the same in the log, every few seconds.)
static void LogStatsIfHeadless() {
  if (!s.StatsOverlay || s.Mode == Network::Mode::Offline || Application::Get().HasWindow())
    return;
  const double now = Now();
  if (now < s.NextStatsLog)
    return;
  s.NextStatsLog = now + 5.0;
  const Network::Stats stats = Network::GetStats();
  CE_CLI_INFO("Network: {} | ping {} ms | in {} out {} | loss {:.1f}% | {} clients | {} objects", ModeText(), stats.PingMs,
              Rate(stats.InBytesPerSecond), Rate(stats.OutBytesPerSecond), (1.0f - stats.Quality) * 100.0f, stats.Clients,
              stats.Objects);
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
  LogStatsIfHeadless();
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

bool Network::LoadServerConfig(const std::filesystem::path &path, ServerConfig &out) {
  try {
    const YAML::Node root = YAML::LoadFile(path.string());
    out.Port = (uint16_t)root["Port"].as<int>(out.Port);
    out.MaxClients = (uint32_t)std::max(1, root["MaxClients"].as<int>((int)out.MaxClients));
    out.TickRate = std::clamp(root["TickRate"].as<int>(out.TickRate), 1, 120);
    out.Scene = root["Scene"].as<std::string>(out.Scene);
    out.Headless = root["Headless"].as<bool>(out.Headless);
    return true;
  } catch (const std::exception &e) {
    CE_CLI_ERROR("Network: couldn't read the server config {}: {}", path.string(), e.what());
    return false;
  }
}

bool Network::SaveServerConfig(const std::filesystem::path &path, const ServerConfig &config) {
  YAML::Emitter out;
  out << YAML::BeginMap;
  out << YAML::Key << "Port" << YAML::Value << (int)config.Port;
  out << YAML::Key << "MaxClients" << YAML::Value << config.MaxClients;
  out << YAML::Key << "TickRate" << YAML::Value << config.TickRate;
  out << YAML::Key << "Scene" << YAML::Value << config.Scene;
  out << YAML::Key << "Headless" << YAML::Value << config.Headless;
  out << YAML::EndMap;
  std::ofstream file(path);
  file << "# A CatEngine dedicated server: CatRuntime --server-config " << path.filename().string() << "\n"
       << "# Port: the UDP port clients connect to. Scene: the scene it plays (empty: the start scene).\n"
       << "# Headless: no window (a dedicated server).\n"
       << out.c_str() << "\n";
  return (bool)file;
}

Network::LaunchRequest Network::ParseCommandLine(int argc, char **argv) {
  LaunchRequest request;
  bool portGiven = false, maxGiven = false, tickGiven = false;
  ServerConfig overrides;
  for (int i = 1; i < argc; ++i) {
    const std::string_view arg = argv[i];
    const bool hasValue = i + 1 < argc;
    if (arg == "--server") {
      request.Server = true;
    } else if (arg == "--server-config" && hasValue) {
      request.Server = true;
      request.ConfigPath = argv[++i];
    } else if (arg == "--port" && hasValue) {
      overrides.Port = (uint16_t)std::atoi(argv[++i]);
      portGiven = true;
    } else if (arg == "--max-clients" && hasValue) {
      overrides.MaxClients = (uint32_t)std::max(1, std::atoi(argv[++i]));
      maxGiven = true;
    } else if (arg == "--tick-rate" && hasValue) {
      overrides.TickRate = std::clamp(std::atoi(argv[++i]), 1, 120);
      tickGiven = true;
    } else if (arg == "--connect" && hasValue) {
      request.Connect = argv[++i];
    } else if (arg == "--net-stats") {
      request.StatsOverlay = true;
    } else if (arg == "--headless") {
      request.Headless = true;
    }
  }
  if (!request.ConfigPath.empty()) {
    request.ConfigLoaded = LoadServerConfig(request.ConfigPath, request.Config);
    request.Headless |= request.ConfigLoaded && request.Config.Headless;
  }
  // The command line wins over the file.
  if (portGiven)
    request.Config.Port = overrides.Port;
  if (maxGiven)
    request.Config.MaxClients = overrides.MaxClients;
  if (tickGiven)
    request.Config.TickRate = overrides.TickRate;
  return request;
}

void Network::Start(const LaunchRequest &request) {
  if (request.StatsOverlay)
    SetStatsOverlay(true);
  if (request.Server) {
    if (!request.ConfigPath.empty() && !request.ConfigLoaded)
      return; // (said why)
    StartServer(request.Config);
  } else if (!request.Connect.empty()) {
    Connect(request.Connect);
  }
}

void Network::StartFromCommandLine(int argc, char **argv) { Start(ParseCommandLine(argc, argv)); }

} // namespace CatEngine
