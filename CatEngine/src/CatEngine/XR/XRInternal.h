#pragma once

// XR's state and the pieces its files share (XR.cpp runs the frame; XRSession.cpp talks to OpenXR;
// XRHands.cpp works out fingers and gestures; XRSimulator.cpp stands in without a headset;
// XRInteraction.cpp runs the XR components). Not for anything outside XR/: use XR.h.

#include "CatEngine/Core/UUID.h"
#include "CatEngine/XR/XRTypes.h"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <array>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace CatEngine {

class Entity;
class Scene;
struct XRRigComponent;

namespace XRDetail {

struct HandState {
  XRInputSource Source = XRInputSource::None;
  std::string Profile;              // the controller's interaction profile ("/interaction_profiles/valve/index_controller")
  XRPose Grip, Aim;                 // the hand's hold, and the pointing ray
  float Trigger = 0.0f, Squeeze = 0.0f;
  glm::vec2 Stick{0.0f};
  std::array<bool, (size_t)XRButton::Count> Buttons{}, Previous{};
  std::array<bool, (size_t)XRTouch::Count> Touches{};
  // Hand tracking
  bool Tracked = false;    // real (or simulated) tracked fingers
  bool HasJoints = false;  // joints to show: tracked, or made from a controller's buttons
  std::array<XRPose, (size_t)XRHandJoint::Count> Joints{};
  std::array<float, (size_t)XRHandJoint::Count> Radii{};
  float Pinch = 0.0f, Fist = 0.0f;  // 0..1
  std::array<float, (size_t)XRFinger::Count> Curl{};        // 0 straight .. 1 fully curled
  std::array<float, (size_t)XRFinger::Count> FingerPinch{}; // thumb tip to each fingertip (thumb's: 0)
  std::array<bool, (size_t)XRFinger::Count> PinchDown{}, PreviousPinchDown{}; // (on past 0.8, off under 0.6)
  XRGesture Gesture = XRGesture::None, PreviousGesture = XRGesture::None;
  XRGesture Candidate = XRGesture::None; // (a new shape is taken once it holds a few frames)
  int CandidateFrames = 0;
  // Interaction bookkeeping (the XR components)
  UUID Holding = 0;                 // the object this hand holds (XR Grabbable)
  bool Teleporting = false;         // aiming a teleport (the UI pointer steps aside)
  glm::vec3 Velocity{0.0f};         // the grip's, world space, smoothed (for throwing)
  glm::vec3 LastWorld{0.0f};
  bool HasLastWorld = false;
  // Physical hands (the rig's PhysicalHands): where the hand stopped last frame (rig space), and
  // whether it's stopped at something now.
  glm::vec3 PhysicalPosition{0.0f};
  bool HasPhysical = false, Stopped = false;
  XRPose TrackedGrip; // (the grip where the controller is, before it was stopped: rig space)
};

struct Overrides { // the simulator's: values a script or test forces, over the keyboard's
  bool Active = false;
  std::array<bool, 2> HandTracked{};                                   // simulated tracked hands
  std::array<std::array<float, (size_t)XRFinger::Count>, 2> Curls{};   // their fingers' curls
  std::array<float, 2> Pinch{};                                        // thumb and a fingertip together
  std::array<XRFinger, 2> PinchFinger{XRFinger::Index, XRFinger::Index}; // (which one)
  XRPose Head;
  std::array<XRPose, 2> Grip, Aim;
  std::array<float, 2> Trigger{}, Squeeze{};
  std::array<glm::vec2, 2> Stick{};
  std::array<std::array<bool, (size_t)XRButton::Count>, 2> Buttons{};
  // Fingers on the controller (off the trigger: pointing; off the stick and buttons: thumb up).
  std::array<std::array<bool, (size_t)XRTouch::Count>, 2> Touches{{{true, true, false, false}, {true, true, false, false}}};
};

// A named place kept between runs (XR::SaveAnchor).
struct Anchor {
  XRPose Pose;              // rig-relative, now (an anchor's follows the room as tracking corrects)
  std::string Uuid;         // the headset's anchor for it, saved there ("" for none)
  bool Located = false;     // a headset anchor has been found and located this session
  bool WantsAnchor = false; // a headset anchor is to be made for it (when the session can)
  bool Querying = false;    // being looked for among the headset's saved anchors
  uint64_t Space = 0;       // (its XrSpace, while the session has it)
};

struct State {
  bool Running = false;    // frames are going to a headset
  bool Focused = false;    // and it has input
  bool Simulated = false;  // no headset: the simulator stands in
  std::string RuntimeName, SystemName;
  UUID Rig = 0;            // the XR Rig's object (0: none in the playing scene)
  Scene *RigScene = nullptr;
  uint64_t UpdatedFrame = 0; // the application frame XR last updated in (none: it's shut down)
  XRPose Head;
  std::array<HandState, 2> Hands;
  Overrides Override;
  // Requests from the game, done as the frame ends
  std::array<float, 2> VibrateAmplitude{}, VibrateDuration{};
  // Passthrough: wanted by the game, and how the headset does it (None: it can't, or it's off)
  XRDevice Device = XRDevice::StandardHMD; // (the project's, read when XR starts)
  bool PassthroughWanted = false;
  XRPassthroughMode PassthroughAvailable = XRPassthroughMode::None; // the best the headset has
  XRPassthroughMode Passthrough = XRPassthroughMode::None;          // what's showing now
  // Saved places
  std::map<std::string, Anchor> Anchors;
  XRPersistence Persistence = XRPersistence::None;
  bool AnchorsChanged = false; // (to be written to disk)
  std::vector<Anchor> ErasedAnchors; // (their headset copies to be erased)
  // UI used like a touch screen (XR::SetTouchOnly): the objects at its top.
  std::vector<UUID> TouchOnly;
  // The simulator's own state (the keyboard and mouse)
  float SimYaw = 0.0f, SimPitch = 0.0f;
  bool SimHands = false, SimHandsKeyHeld = false;
};

State &Get();

// The rig's place in the world (poses are relative to it). False without a rig.
bool RigTransform(glm::vec3 &position, glm::quat &rotation);
XRPose ToWorld(const XRPose &pose);

// Presses with hysteresis: firmly in to press, well out to let go.
inline void Threshold(bool &button, float value) { button = button ? value > 0.45f : value > 0.7f; }

// ---- XRHands.cpp ----
// OpenXR's two frames for a hand. The palm joint's: -Z toward the fingers, +Y out of the back of the
// hand. A controller's grip: -Z forward through the fist, +Y up, +X to the right (on both hands), at
// the middle of what's held, in front of the palm. A tracked hand's grip comes from its palm; a hand
// posed by a controller has its palm from the grip.
XRPose GripFromPalm(const XRPose &palm, int h);
XRPose PalmFromGrip(const XRPose &grip, int h);
// A hand's joints made from finger curls (thumb, index, middle, ring, little: 0 straight .. 1
// curled) around a palm pose: the simulator's tracked hands, and hands posed by controllers.
void SynthesizeJoints(HandState &hand, int h, const XRPose &palm, const std::array<float, 5> &curls, float pinch = 0.0f,
                      XRFinger pinchFinger = XRFinger::Index, float thumbUp = 0.0f);
// Each hand after its input is read: tracked fingers drive it; a controller can pose a hand model.
void UpdateHands(bool modelsWithControllers);

// ---- XRSimulator.cpp ----
void Simulate(const XRRigComponent &rig, bool headsetConnecting);

// ---- XRSession.cpp: the OpenXR side ----
namespace Session {
enum class Status { Idle, NoRuntime, NoHeadset, Refused, Connected };
bool HasSession();       // a headset's session exists (it may not be running yet)
bool IsRunning();        // frames go to it
Status GetStatus();
void ResetStatus();
// Looks for the runtime and a headset (while there's no session): on a desktop on a thread of its
// own, each call seeing whether it's found one.
void Connect(const XRRigComponent &rig);
bool IsSearching(); // a search is running (Connect again soon to see what it found)
// The start of a frame: last frame's images back and shown, events handled (a headset that went
// away: its session gone). False when the session is gone.
void Poll();
// Waits for the headset's frame and begins it, reading the head, controllers, hands and anchors.
// False when there's no frame to render this time.
bool BeginFrame(bool &shouldRender);
// Each eye rendered from where the headset says it is (the rig at `origin`, turned by `rotation`).
void RenderEyes(Scene &scene, const glm::vec3 &origin, const glm::quat &rotation, const XRRigComponent &rig);
void UpdatePassthrough(bool running);
void Vibrate();
void DestroySession();
void DestroyAll(); // (the instance too: the runtime unloaded)
void ReleaseEyeTargets(); // (the scene's rendering is gone: they're made again when needed)
} // namespace Session

// ---- XRInteraction.cpp ----
// The arm of the player's own avatar (one with an XR Avatar following this headset) for a hand
// (0 left, 1 right), its grip turned as given (world): the shoulder (world), how far it reaches
// (shoulder to wrist) and the wrist from the grip. False: no such avatar posed yet.
bool OwnAvatarArm(Scene &scene, int hand, const glm::quat &gripRotation, glm::vec3 &shoulder, float &reach, glm::vec3 &wristFromGrip);

// ---- XR.cpp ----
void LoadAnchors();
void SaveAnchors();

} // namespace XRDetail

} // namespace CatEngine
