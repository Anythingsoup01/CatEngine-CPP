#include "cepch.h" // IWYU pragma: keep

#include "CatEngine/XR/XR.h"
#include "CatEngine/XR/XRInternal.h"

#include "CatEngine/Core/Application.h"
#include "CatEngine/Core/DataPath.h"
#include "CatEngine/Math/Math.h"
#include "CatEngine/Physics/PhysicsQueries.h"
#include "CatEngine/Project/Project.h"
#include "CatEngine/Renderer/Mesh.h"
#include "CatEngine/Scene/Components/Components.h"
#include "CatEngine/Scene/Entity.h"
#include "CatEngine/Scene/Scene.h"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace CatEngine {

// ---- Names ------------------------------------------------------------------------------------

const char *XRDeviceName(XRDevice device) {
  static const char *names[] = {"Standard HMD", "Quest 2", "Quest 3"};
  return (size_t)device < 3 ? names[(size_t)device] : "?";
}

XRDevice XRDeviceFromName(const char *name) {
  for (size_t i = 0; name && i < (size_t)XRDevice::Count; ++i)
    if (std::string_view(name) == XRDeviceName((XRDevice)i))
      return (XRDevice)i;
  return XRDevice::StandardHMD;
}

const char *XRPassthroughModeName(XRPassthroughMode m) {
  static const char *names[] = {"Off", "Passthrough Layer", "Alpha Blend", "Chroma Key"};
  return (size_t)m < 4 ? names[(size_t)m] : "?";
}

const char *XRPersistenceName(XRPersistence p) {
  static const char *names[] = {"None (seated space)", "Room space", "Spatial anchors"};
  return (size_t)p < 3 ? names[(size_t)p] : "?";
}

const char *XRGestureName(XRGesture g) {
  static const char *names[] = {"None", "Open",  "Fist",  "Point", "Peace", "Thumbs Up", "Pinch", "OK", "Middle Pinch",
                                "Ring Pinch", "Little Pinch", "Gun", "Three", "Four", "Horns", "Call Me"};
  static_assert(sizeof(names) / sizeof(names[0]) == (size_t)XRGesture::Count);
  return (size_t)g < (size_t)XRGesture::Count ? names[(size_t)g] : "?";
}

namespace XRDetail {

State &Get() {
  static State s_State;
  return s_State;
}

namespace {

// The rig being run, and what it changed that's put back when it stops.
struct RigRun {
  glm::vec4 Background{0.0f, 0.0f, 0.0f, 1.0f}; // (the Head camera's own)
  int ShownMode = -1;                           // (the passthrough mode its background shows)
  int BlocksShown[2] = {-1, -1};                // (the controller hands' shown state, last set)
  float Retry = 0.0f;                           // (seconds until a headset is looked for again)
  XRRigComponent Settings;                      // (the rig's, this frame: for rendering)
  UUID Head = 0, LeftHand = 0, RightHand = 0;
};
RigRun s_Run;

Entity RigEntity() {
  const State &st = Get();
  return st.RigScene && st.Rig ? st.RigScene->GetEntityByUUID(st.Rig) : Entity{};
}

// The rig's children it moves: the Head (the first camera under it) and the hands, by name.
void FindRigParts(Entity rig) {
  s_Run.Head = s_Run.LeftHand = s_Run.RightHand = 0;
  std::vector<Entity> open{rig};
  while (!open.empty()) {
    Entity e = open.front();
    open.erase(open.begin());
    if (e != rig) {
      if (!s_Run.Head && e.HasComponent<CameraComponent>())
        s_Run.Head = e.GetUUID();
      const std::string &name = e.GetName();
      if (!s_Run.LeftHand && name == "Left Hand")
        s_Run.LeftHand = e.GetUUID();
      if (!s_Run.RightHand && name == "Right Hand")
        s_Run.RightHand = e.GetUUID();
    }
    for (UUID child : e.GetComponent<RelationshipComponent>().Children)
      if (Entity c = rig.GetScene()->GetEntityByUUID(child))
        open.push_back(c);
  }
}

Entity Part(UUID id) {
  const State &st = Get();
  return id && st.RigScene ? st.RigScene->GetEntityByUUID(id) : Entity{};
}

void Apply(Entity e, const XRPose &pose) {
  if (!e || !pose.Valid)
    return;
  auto &tc = e.GetComponent<TransformComponent>();
  tc.LocalPosition = pose.Position;
  tc.LocalRotation = glm::eulerAngles(pose.Rotation);
}

// The Head camera's background: see-through for passthrough (or the streamer's key colour), its
// own colour otherwise.
void ShowPassthrough() {
  const XRPassthroughMode mode = Get().Passthrough;
  if ((int)mode == s_Run.ShownMode)
    return;
  Entity head = Part(s_Run.Head);
  if (!head || !head.HasComponent<CameraComponent>())
    return;
  s_Run.ShownMode = (int)mode;
  glm::vec4 &background = head.GetComponent<CameraComponent>().BackgroundColor;
  switch (mode) {
  case XRPassthroughMode::Layer:
  case XRPassthroughMode::AlphaBlend:
    background = glm::vec4(0.0f);
    break;
  case XRPassthroughMode::ChromaKey:
    background = glm::vec4(s_Run.Settings.ChromaKeyColor, 1.0f);
    break;
  default:
    background = s_Run.Background;
    break;
  }
}

// Physical hands: each hand from where it was last frame (riding along with the rig) toward where
// the controller is, no further than an arm's length from its shoulder, stopping at what it meets
// and sliding along it. The hand's poses (hold, aim, joints) move to where it stopped.
void ConstrainHands(Scene &scene) {
  State &st = Get();
  const XRRigComponent &settings = s_Run.Settings;
  glm::vec3 rp;
  glm::quat rq;
  const XRPose head = ToWorld(st.Head);
  for (HandState &h : st.Hands)
    h.TrackedGrip = h.Grip;
  if (!settings.PhysicalHands || !head.Valid || !RigTransform(rp, rq)) {
    for (HandState &h : st.Hands)
      h.HasPhysical = h.Stopped = false;
    return;
  }
  glm::vec3 facing = head.Rotation * glm::vec3(0.0f, 0.0f, -1.0f);
  facing.y = 0.0f;
  const glm::quat yaw = glm::length(facing) > 1e-3f ? glm::quatLookAt(glm::normalize(facing), glm::vec3(0, 1, 0)) : rq;
  PhysicsQueries::Options options;
  options.Ignore = st.Rig;   // (the rig and everything on it)
  options.Dynamic = false;   // (loose things are pushed by what's held, not stopped at)
  options.LayerMask = settings.HandLayers;
  for (const HandState &h : st.Hands)
    options.IgnoreAlso.push_back(h.Holding);
  for (auto id : scene.GetAllComponentsWith<XRAvatarComponent>())
    options.IgnoreAlso.push_back(Entity{id, &scene}.GetUUID()); // (the player's own body)
  const glm::quat toRig = glm::inverse(rq);
  const float radius = settings.HandRadius;
  for (int i = 0; i < 2; ++i) {
    HandState &h = st.Hands[i];
    if (!h.Grip.Valid) {
      h.HasPhysical = h.Stopped = false;
      continue;
    }
    const glm::vec3 tracked = rp + rq * h.Grip.Position;
    // No further than the arm reaches: the player's own avatar's arm when it has one (its wrist
    // no further from its shoulder than the arm is long), else the rig's ArmLength from about
    // where a shoulder is.
    glm::vec3 shoulder, wrist;
    float reach;
    glm::vec3 target = tracked;
    if (OwnAvatarArm(scene, i, rq * h.Grip.Rotation, shoulder, reach, wrist)) {
      const glm::vec3 w = tracked + wrist;
      if (glm::distance(shoulder, w) > reach)
        target = shoulder + glm::normalize(w - shoulder) * reach - wrist;
    } else {
      shoulder = head.Position + yaw * glm::vec3(i == 0 ? -0.18f : 0.18f, -0.22f, 0.08f);
      if (glm::distance(shoulder, target) > settings.ArmLength)
        target = shoulder + glm::normalize(target - shoulder) * settings.ArmLength;
    }
    // From last frame's place (a far jump, a teleport say, starts again from the shoulder: the
    // hand can't get to the far side of a wall).
    const glm::vec3 last = rp + rq * h.PhysicalPosition;
    const bool fromShoulder = !h.HasPhysical || glm::distance(last, target) > 0.75f;
    const glm::vec3 start = fromShoulder ? shoulder : last;
    glm::vec3 at = target;
    PhysicsQueries::Hit hit;
    bool stopped = false;
    if (glm::distance(start, target) > 1e-4f && PhysicsQueries::SphereCast(scene, start, target, radius, options, hit)) {
      if (fromShoulder && hit.Distance <= 0.0f) {
        at = target; // (the shoulder itself in something: nothing to go by)
      } else {
        stopped = true;
        const glm::vec3 move = target - start;
        const float length = glm::length(move);
        at = start + move * std::max(hit.Distance - 0.002f / length, 0.0f);
        // What's left of the move, along the surface (once: corners stop it).
        const glm::vec3 rest = target - at;
        const glm::vec3 slide = rest - hit.Normal * glm::dot(rest, hit.Normal);
        PhysicsQueries::Hit next;
        if (glm::length(slide) > 1e-4f) {
          if (!PhysicsQueries::SphereCast(scene, at, at + slide, radius, options, next))
            at += slide;
          else
            at += slide * std::max(next.Distance - 0.002f / glm::length(slide), 0.0f);
        }
      }
    }
    if (stopped && !h.Stopped)
      XR::Vibrate((XRHand)i, 0.25f, 0.03f); // (the hand came up against something)
    h.Stopped = stopped;
    h.PhysicalPosition = toRig * (at - rp);
    h.HasPhysical = true;
    const glm::vec3 shift = toRig * (at - tracked);
    if (glm::length(shift) < 1e-6f)
      continue;
    h.Grip.Position += shift;
    if (h.Aim.Valid)
      h.Aim.Position += shift;
    if (h.HasJoints)
      for (XRPose &joint : h.Joints)
        joint.Position += shift;
  }
}

void ApplyPoses(Scene &scene, float dt) {
  State &st = Get();
  Apply(Part(s_Run.Head), st.Head);
  Apply(Part(s_Run.LeftHand), st.Hands[0].Grip);
  Apply(Part(s_Run.RightHand), st.Hands[1].Grip);
  // The Left / Right Hand objects stand for controllers: hidden while a hand shows as a hand
  // (tracked fingers, or a hand model posed by the controller).
  const UUID blocks[2] = {s_Run.LeftHand, s_Run.RightHand};
  for (int h = 0; h < 2; ++h) {
    const int show = st.Hands[h].HasJoints ? 0 : 1;
    if (Entity block = Part(blocks[h]); block && show != s_Run.BlocksShown[h]) {
      scene.SetEntityActive(block, show == 1);
      s_Run.BlocksShown[h] = show;
    }
  }
  // Hands' world velocities (for throwing), smoothed over a few frames.
  for (HandState &h : st.Hands) {
    if (!h.Grip.Valid || dt <= 0.0f) {
      h.HasLastWorld = false;
      h.Velocity = glm::vec3(0.0f);
      continue;
    }
    const glm::vec3 world = ToWorld(h.Grip).Position;
    if (h.HasLastWorld)
      h.Velocity = glm::mix(h.Velocity, (world - h.LastWorld) / dt, 0.5f);
    h.LastWorld = world;
    h.HasLastWorld = true;
  }
  if (s_Run.Settings.ShowHandJoints)
    for (HandState &h : st.Hands) {
      if (!h.HasJoints)
        continue;
      auto at = [&](int j) { return ToWorld(h.Joints[j]).Position; };
      const glm::vec4 bone(0.4f, 0.8f, 1.0f, 1.0f), joint(1.0f);
      for (int finger = 0; finger < 5; ++finger) { // (each finger, from the wrist out)
        const int first = 2 + finger * 5 - (finger > 0 ? 1 : 0), count = finger == 0 ? 4 : 5;
        glm::vec3 previous = at((int)XRHandJoint::Wrist);
        for (int j = first; j < first + count; ++j) {
          scene.AddScriptLine(previous, at(j), bone);
          previous = at(j);
        }
      }
      for (int j = 0; j < (int)XRHandJoint::Count; ++j) {
        const glm::vec3 p = at(j);
        const float r = std::max(h.Radii[j] * 2.0f, 0.006f) * 0.5f;
        for (int axis = 0; axis < 3; ++axis) {
          glm::vec3 d(0.0f);
          d[axis] = r;
          scene.AddScriptLine(p - d, p + d, joint);
        }
      }
    }
}

// A rig starts running: what it needs from the project, its places, the camera's own background.
void StartRig(Scene &scene, Entity rig) {
  State &st = Get();
  const bool keepSession = Session::HasSession();
  st.Rig = rig.GetUUID();
  st.RigScene = &scene;
  st.Hands = {};
  st.Override = {};
  st.TouchOnly.clear();
  st.VibrateAmplitude = st.VibrateDuration = {};
  st.Anchors.clear();
  st.ErasedAnchors.clear();
  st.AnchorsChanged = false;
  st.SimYaw = st.SimPitch = 0.0f;
  st.SimHands = st.SimHandsKeyHeld = false;
  const auto &settings = rig.GetComponent<XRRigComponent>();
  st.PassthroughWanted = settings.Passthrough;
  const XRDevice device = XRDeviceFromName(Project::GetActive() ? Project::GetConfig().XR.Device.c_str() : "");
  if (keepSession && device != st.Device) {
    Session::DestroyAll(); // (made for another headset: its features asked again)
  }
  st.Device = device;
  s_Run = {};
  FindRigParts(rig);
  if (Entity head = Part(s_Run.Head))
    s_Run.Background = head.GetComponent<CameraComponent>().BackgroundColor;
  LoadAnchors();
  if (!Session::HasSession())
    Session::ResetStatus();
  const XRSimulatorMode sim = settings.Simulator;
  CE_CLI_INFO("XR: rig '{}' started, made for: {}; {}", rig.GetName(), XRDeviceName(st.Device),
              sim == XRSimulatorMode::Always          ? "simulator only"
              : sim == XRSimulatorMode::WhenNoHeadset ? "looking for a headset (the simulator meanwhile)"
                                                      : "looking for a headset");
}

// The rig stops: its places saved, its camera as it was.
void StopRig() {
  State &st = Get();
  if (st.AnchorsChanged)
    SaveAnchors();
  if (Entity head = Part(s_Run.Head))
    head.GetComponent<CameraComponent>().BackgroundColor = s_Run.Background;
  st.Rig = 0;
  st.RigScene = nullptr;
  st.Simulated = false;
  s_Run = {};
}

void ShutdownAll() {
  State &st = Get();
  if (st.Rig)
    StopRig();
  Session::DestroyAll();
  Session::ResetStatus();
  st = {};
}

std::filesystem::path AnchorFile() {
  const std::filesystem::path data = GetDataPath();
  return data.empty() ? data : data / "xr_anchors.txt";
}

} // namespace

bool RigTransform(glm::vec3 &position, glm::quat &rotation) {
  Entity rig = RigEntity();
  if (!rig)
    return false;
  glm::vec3 euler, scale;
  Math::DecomposeTransform(rig.GetWorldTransform(), position, euler, scale);
  rotation = glm::quat(euler);
  return true;
}

XRPose ToWorld(const XRPose &pose) {
  glm::vec3 rp;
  glm::quat rq;
  if (!pose.Valid || !RigTransform(rp, rq))
    return pose;
  return MakeXRPose(rp + rq * pose.Position, rq * pose.Rotation, true);
}

// Saved places, on disk: one line each, "name|x y z qx qy qz qw|uuid" (rig space; uuid may be empty).
void LoadAnchors() {
  const std::filesystem::path file = AnchorFile();
  std::ifstream in(file);
  if (file.empty() || !in)
    return;
  State &st = Get();
  std::string line;
  while (std::getline(in, line)) {
    const size_t a = line.find('|'), b = a == std::string::npos ? a : line.find('|', a + 1);
    if (b == std::string::npos)
      continue;
    Anchor anchor;
    std::istringstream pose(line.substr(a + 1, b - a - 1));
    glm::vec3 &p = anchor.Pose.Position;
    glm::quat &q = anchor.Pose.Rotation;
    if (!(pose >> p.x >> p.y >> p.z >> q.x >> q.y >> q.z >> q.w))
      continue;
    anchor.Pose.Valid = true;
    anchor.Uuid = line.substr(b + 1);
    st.Anchors[line.substr(0, a)] = anchor;
  }
}

void SaveAnchors() {
  State &st = Get();
  st.AnchorsChanged = false;
  const std::filesystem::path file = AnchorFile();
  if (file.empty())
    return;
  std::error_code error;
  std::filesystem::create_directories(file.parent_path(), error);
  std::ofstream out(file, std::ios::trunc);
  if (!out) {
    CE_CLI_WARN("XR: couldn't save places to {}", file.string());
    return;
  }
  for (const auto &[name, a] : st.Anchors) {
    if (!a.Pose.Valid || name.find_first_of("|\n") != std::string::npos)
      continue;
    const glm::vec3 &p = a.Pose.Position;
    const glm::quat &q = a.Pose.Rotation;
    out << name << '|' << p.x << ' ' << p.y << ' ' << p.z << ' ' << q.x << ' ' << q.y << ' ' << q.z << ' ' << q.w << '|' << a.Uuid << '\n';
  }
}

} // namespace XRDetail

using namespace XRDetail;

// ---- The frame --------------------------------------------------------------------------------

void XR::Update(Scene &scene, float dt) {
  CE_PROFILE_FUNCTION();
  if (Application::Get().IsHeadless())
    return; // (a dedicated server has no headset and nobody to show it to)
  State &st = Get();
  // The rig: the first active one in the scene.
  Entity rig;
  for (auto id : scene.GetAllComponentsWith<XRRigComponent>()) {
    Entity e{id, &scene};
    if (e.GetComponent<ObjectStateComponent>().Active) {
      rig = e;
      break;
    }
  }
  if (!rig) {
    if (st.Rig && st.RigScene == &scene)
      StopRig(); // (removed or switched off: the session ends as the frame does)
    return;
  }
  if (st.Rig != rig.GetUUID() || st.RigScene != &scene) {
    if (st.Rig)
      StopRig();
    StartRig(scene, rig);
  }
  st.UpdatedFrame = Application::Get().GetFrameCount();
  s_Run.Settings = rig.GetComponent<XRRigComponent>();
  const XRRigComponent &settings = s_Run.Settings;
  for (HandState &h : st.Hands)
    h.Previous = h.Buttons;

  Session::Poll();
  const bool connected = Session::HasSession();
  if (!connected && settings.Simulator != XRSimulatorMode::Always && (s_Run.Retry -= dt) <= 0.0f) {
    Session::Connect(settings);
    // (a search under way: asked again shortly; else looked for again in a while)
    const auto status = Session::GetStatus();
    s_Run.Retry = Session::IsSearching() ? 0.1f
                  : status == Session::Status::NoRuntime || status == Session::Status::Refused ? 10.0f
                                                                                               : 2.0f;
  }

  bool shouldRender = false;
  const bool running = Session::IsRunning();
  st.Running = running;
  if (running) {
    st.Simulated = false;
    if (Session::BeginFrame(shouldRender))
      Session::UpdatePassthrough(true);
  } else if (settings.Simulator == XRSimulatorMode::Always ||
             (settings.Simulator == XRSimulatorMode::WhenNoHeadset && !connected)) {
    Session::UpdatePassthrough(false);
    Simulate(settings, Session::HasSession());
  } else {
    Session::UpdatePassthrough(false);
    st.Simulated = st.Focused = false;
    for (HandState &h : st.Hands)
      h.Source = XRInputSource::None, h.Tracked = false, h.Buttons = {}, h.Trigger = h.Squeeze = 0.0f, h.Stick = glm::vec2(0.0f);
  }
  ShowPassthrough();
  UpdateHands(settings.HandModelsWithControllers);
  ConstrainHands(scene);
  ApplyPoses(scene, dt);
  Session::Vibrate();
  if (st.AnchorsChanged)
    SaveAnchors();
}

void XR::Render(Scene &scene) {
  CE_PROFILE_FUNCTION();
  const State &st = Get();
  if (!st.Rig || st.RigScene != &scene)
    return;
  glm::vec3 origin;
  glm::quat rotation;
  if (RigTransform(origin, rotation))
    Session::RenderEyes(scene, origin, rotation, s_Run.Settings);
}

void XR::OnSceneStop(Scene &scene) {
  State &st = Get();
  if (st.RigScene != &scene)
    return;
  StopRig();
  // (the scene's render textures go with it: the eyes' are made again for the next one)
  Session::ReleaseEyeTargets();
}

void XR::EndOfFrame() {
  State &st = Get();
  // No scene ran a rig this frame (play stopped, a scene without one): XR shuts down, the
  // runtime let go of. A scene loading another with a rig keeps the headset's session.
  if (st.UpdatedFrame == Application::Get().GetFrameCount())
    return;
  if (st.Rig || Session::HasSession() || Session::GetStatus() != Session::Status::Idle)
    ShutdownAll();
}

void XR::Shutdown() { ShutdownAll(); }

Entity XR::CreateRig(Scene &scene, UUID parent) {
  // (CreateEntity sets an object's parent; the parent's list of children is filled in here.)
  auto create = [&scene](const char *name, UUID under) {
    Entity e = scene.CreateEntity(name, under);
    if (Entity p = under ? scene.GetEntityByUUID(under) : Entity{})
      p.GetComponent<RelationshipComponent>().Children.push_back(e.GetUUID());
    return e;
  };
  Entity rig = create("XR Rig", parent);
  rig.AddComponent<XRRigComponent>();
  rig.AddComponent<XRLocomotionComponent>();
  rig.AddComponent<XRUIPointerComponent>();
  const UUID id = rig.GetUUID();

  Entity head = create("Head", id);
  head.GetComponent<TransformComponent>().LocalPosition = {0.0f, 1.65f, 0.0f};
  auto &camera = head.AddComponent<CameraComponent>();
  camera.Primary = true;
  camera.Camera.SetPerspective(glm::radians(70.0f), 0.05f, 500.0f);
  camera.BackgroundColor = {0.45f, 0.62f, 0.85f, 1.0f};

  // The controllers: small blocks (hidden while a hand shows as a hand).
  const AssetHandle cube = MeshLibrary::GetPrimitiveHandle(MeshPrimitive::Cube);
  for (int h = 0; h < 2; ++h) {
    Entity hand = create(h == 0 ? "Left Hand" : "Right Hand", id);
    auto &tc = hand.GetComponent<TransformComponent>();
    tc.LocalPosition = {h == 0 ? -0.2f : 0.2f, 1.2f, -0.3f};
    tc.LocalScale = {0.05f, 0.05f, 0.12f};
    hand.AddComponent<MeshRendererComponent>(cube);
  }
  for (int h = 0; h < 2; ++h) {
    Entity model = create(h == 0 ? "Left Hand Model" : "Right Hand Model", id);
    model.AddComponent<XRHandModelComponent>().Hand = h;
  }
  return rig;
}

// ---- Queries ----------------------------------------------------------------------------------

namespace {
const HandState &H(XRHand hand) { return Get().Hands[(size_t)hand == 1 ? 1 : 0]; }
size_t F(XRFinger f) { return std::min((size_t)f, (size_t)XRFinger::Count - 1); }
} // namespace

bool XR::IsRunning() { return Get().Running; }
bool XR::IsSimulated() { return Get().Simulated; }
bool XR::IsFocused() { return Get().Focused || Get().Simulated; }
const std::string &XR::GetRuntimeName() { return Get().RuntimeName; }
const std::string &XR::GetSystemName() { return Get().SystemName; }
UUID XR::GetRig() { return Get().Rig; }

XRPose XR::GetHeadPose() { return Get().Head; }
XRPose XR::GetHandPose(XRHand hand) { return H(hand).Grip; }
XRPose XR::GetAimPose(XRHand hand) { return H(hand).Aim; }
XRPose XR::ToWorld(const XRPose &pose) { return XRDetail::ToWorld(pose); }
glm::vec3 XR::GetHandVelocity(XRHand hand) { return H(hand).Velocity; }

XRInputSource XR::GetInputSource(XRHand hand) { return H(hand).Source; }
const std::string &XR::GetControllerProfile(XRHand hand) { return H(hand).Profile; }
float XR::GetTrigger(XRHand hand) { return H(hand).Trigger; }
float XR::GetGrip(XRHand hand) { return H(hand).Squeeze; }
glm::vec2 XR::GetThumbstick(XRHand hand) { return H(hand).Stick; }
bool XR::IsButtonDown(XRHand hand, XRButton b) { return (size_t)b < (size_t)XRButton::Count && H(hand).Buttons[(size_t)b]; }
bool XR::WasPressed(XRHand hand, XRButton b) {
  return (size_t)b < (size_t)XRButton::Count && H(hand).Buttons[(size_t)b] && !H(hand).Previous[(size_t)b];
}
bool XR::WasReleased(XRHand hand, XRButton b) {
  return (size_t)b < (size_t)XRButton::Count && !H(hand).Buttons[(size_t)b] && H(hand).Previous[(size_t)b];
}
bool XR::IsTouched(XRHand hand, XRTouch t) { return (size_t)t < (size_t)XRTouch::Count && H(hand).Touches[(size_t)t]; }

bool XR::IsHandTracked(XRHand hand) { return H(hand).Tracked; }
bool XR::HasHandJoints(XRHand hand) { return H(hand).HasJoints; }
XRPose XR::GetJoint(XRHand hand, XRHandJoint joint) {
  return (size_t)joint < (size_t)XRHandJoint::Count ? H(hand).Joints[(size_t)joint] : XRPose{};
}
float XR::GetJointRadius(XRHand hand, XRHandJoint joint) {
  return (size_t)joint < (size_t)XRHandJoint::Count ? H(hand).Radii[(size_t)joint] : 0.0f;
}
float XR::GetPinch(XRHand hand) { return H(hand).Pinch; }
float XR::GetFist(XRHand hand) { return H(hand).Fist; }
float XR::GetFingerCurl(XRHand hand, XRFinger f) { return H(hand).Curl[F(f)]; }
float XR::GetFingerPinch(XRHand hand, XRFinger f) { return H(hand).FingerPinch[F(f)]; }
XRGesture XR::GetGesture(XRHand hand) { return H(hand).Gesture; }
XRGesture XR::GetPreviousGesture(XRHand hand) { return H(hand).PreviousGesture; }
bool XR::IsPinching(XRHand hand, XRFinger f) { return H(hand).PinchDown[F(f)]; }
bool XR::WasPinching(XRHand hand, XRFinger f) { return H(hand).PreviousPinchDown[F(f)]; }

void XR::Vibrate(XRHand hand, float amplitude, float duration) {
  State &s = Get();
  const size_t h = (size_t)hand == 1 ? 1 : 0;
  s.VibrateAmplitude[h] = std::clamp(amplitude, 0.0f, 1.0f);
  s.VibrateDuration[h] = std::max(duration, 0.0f);
}

void XR::SetTouchOnly(UUID root, bool touchOnly) {
  auto &list = Get().TouchOnly;
  const auto it = std::find(list.begin(), list.end(), root);
  if (touchOnly && it == list.end())
    list.push_back(root);
  else if (!touchOnly && it != list.end())
    list.erase(it);
}

bool XR::IsTouchOnly(UUID object) {
  const State &st = Get();
  if (st.TouchOnly.empty() || !st.RigScene)
    return false;
  for (Entity e = st.RigScene->GetEntityByUUID(object); e;) {
    if (std::find(st.TouchOnly.begin(), st.TouchOnly.end(), e.GetUUID()) != st.TouchOnly.end())
      return true;
    const UUID parent = e.GetComponent<RelationshipComponent>().Parent;
    e = parent ? st.RigScene->GetEntityByUUID(parent) : Entity{};
  }
  return false;
}

UUID XR::GetHeld(XRHand hand) { return H(hand).Holding; }

void XR::SetPassthrough(bool on) { Get().PassthroughWanted = on; }
bool XR::IsPassthroughWanted() { return Get().PassthroughWanted; }
XRPassthroughMode XR::GetPassthroughAvailable() { return Get().PassthroughAvailable; }
XRPassthroughMode XR::GetPassthroughMode() { return Get().Passthrough; }
XRDevice XR::GetDevice() {
  if (Get().Rig)
    return Get().Device;
  return XRDeviceFromName(Project::GetActive() ? Project::GetConfig().XR.Device.c_str() : "");
}

void XR::SaveAnchor(const std::string &name, const XRPose &pose) {
  if (name.empty() || !pose.Valid)
    return;
  Anchor &a = Get().Anchors[name];
  a.Pose = pose;
  a.Located = false;
  a.WantsAnchor = true;
  Get().AnchorsChanged = true;
}

bool XR::GetAnchor(const std::string &name, XRPose &pose) {
  const auto &anchors = Get().Anchors;
  const auto it = anchors.find(name);
  if (it == anchors.end() || !it->second.Pose.Valid)
    return false;
  pose = it->second.Pose;
  return true;
}

bool XR::HasAnchor(const std::string &name) { return Get().Anchors.count(name) != 0; }

void XR::EraseAnchor(const std::string &name) {
  State &s = Get();
  auto it = s.Anchors.find(name);
  if (it == s.Anchors.end())
    return;
  if (!it->second.Uuid.empty() || it->second.Space)
    s.ErasedAnchors.push_back(it->second); // (the session erases the headset's copy)
  s.Anchors.erase(it);
  s.AnchorsChanged = true;
}

bool XR::IsAnchored(const std::string &name) {
  const auto &anchors = Get().Anchors;
  const auto it = anchors.find(name);
  return it != anchors.end() && it->second.Located;
}

XRPersistence XR::GetPersistence() { return Get().Persistence; }

// ---- The simulator, from scripts ---------------------------------------------------------------

namespace {
Overrides &O() {
  Overrides &o = Get().Override;
  o.Active = true;
  return o;
}
size_t Hi(XRHand hand) { return (size_t)hand == 1 ? 1 : 0; }
} // namespace

void XR::SimulateHead(const XRPose &pose) { O().Head = pose; }
void XR::SimulateHand(XRHand hand, const XRPose &grip, const XRPose &aim) {
  Overrides &o = O();
  o.Grip[Hi(hand)] = grip;
  o.Aim[Hi(hand)] = aim;
}
void XR::SimulateTrigger(XRHand hand, float value) { O().Trigger[Hi(hand)] = value; }
void XR::SimulateGrip(XRHand hand, float value) { O().Squeeze[Hi(hand)] = value; }
void XR::SimulateThumbstick(XRHand hand, const glm::vec2 &value) { O().Stick[Hi(hand)] = value; }
void XR::SimulateButton(XRHand hand, XRButton button, bool down) {
  if ((size_t)button < (size_t)XRButton::Count)
    O().Buttons[Hi(hand)][(size_t)button] = down;
}
void XR::SimulateHandTracking(XRHand hand, bool tracked, const std::array<float, 5> &curls, float pinch, XRFinger pinchFinger) {
  Overrides &o = O();
  o.HandTracked[Hi(hand)] = tracked;
  o.Curls[Hi(hand)] = curls;
  o.Pinch[Hi(hand)] = pinch;
  o.PinchFinger[Hi(hand)] = pinchFinger;
}
void XR::ReleaseSimulator() { Get().Override = {}; }

} // namespace CatEngine
