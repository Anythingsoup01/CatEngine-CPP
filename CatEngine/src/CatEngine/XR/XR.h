#pragma once

#include "CatEngine/AssetManager/Asset.h"
#include "CatEngine/Core/UUID.h"
#include "CatEngine/XR/XRTypes.h"

#include <glm/glm.hpp>

#include <array>
#include <string>
#include <vector>

namespace CatEngine {

class Entity;
class Scene;

// ---------------------------------------------------------------------------------------------
// Virtual reality: the headset, controllers and hands (OpenXR), run by the playing scene's XR Rig
// (XRRigComponent). The XR components (Grabbable, Locomotion, UI Pointer, Hand Model, Avatar) and
// scripts (CatScriptCore/XR/XR.h) read it from here.
//
// Poses are relative to the rig (its tracking space), in metres; ToWorld puts them in the world.
// Hand-tracked hands report their pinch as the trigger and a closed fist as the grip, so the same
// code works with either.
// ---------------------------------------------------------------------------------------------
class XR {
public:
  // ---- The engine's: the frame ----
  // The headset's frame begun, its poses and input read, the rig's head and hands placed (before
  // the scene's scripts). Without a rig in the scene: nothing (XR shuts down as the frame ends).
  static void Update(Scene &scene, float dt);
  // The XR components: grabbing, moving, UI pointing, the player's avatar (after scripts, before
  // the network sends what moved).
  static void UpdateComponents(Scene &scene, float dt);
  // Both eyes queued to render, from where everything ended up (after the scene's transforms).
  static void Render(Scene &scene);
  static void OnSceneStop(Scene &scene); // (its rig and rendering gone; the session is kept a frame)
  static void EndOfFrame();              // (Application: shuts down when no scene ran a rig this frame)
  static void Shutdown();                // (the application closing)

  // A ready rig (Create > XR > XR Rig): the XR Rig with Locomotion and a UI Pointer; its Head
  // camera at standing height; Left / Right Hand blocks for controllers; hand models.
  static Entity CreateRig(Scene &scene, UUID parent = 0);

  // The pieces a hand model draws (XRHandModelComponent), in the world: Render3D draws them.
  struct DrawPiece {
    glm::mat4 World{1.0f};
    AssetHandle Mesh = 0;
    AssetHandle Material = 0;
  };
  static void GetHandModelPieces(Entity entity, std::vector<DrawPiece> &out);

  // ---- State ----
  static bool IsRunning();   // a headset is showing the game
  static bool IsSimulated(); // the simulator stands in for one
  static bool IsActive() { return IsRunning() || IsSimulated(); } // either: there's XR input
  static bool IsFocused();
  static const std::string &GetRuntimeName();
  static const std::string &GetSystemName();
  static UUID GetRig(); // the XR Rig's object (0: none)

  // ---- Poses ----
  static XRPose GetHeadPose();
  static XRPose GetHandPose(XRHand hand); // where the hand holds
  static XRPose GetAimPose(XRHand hand);  // the pointing ray (-Z forward)
  static XRPose ToWorld(const XRPose &pose);
  static glm::vec3 GetHandVelocity(XRHand hand); // world, m/s

  // ---- Controllers ----
  static XRInputSource GetInputSource(XRHand hand);
  static const std::string &GetControllerProfile(XRHand hand);
  static float GetTrigger(XRHand hand); // 0..1
  static float GetGrip(XRHand hand);    // 0..1
  static glm::vec2 GetThumbstick(XRHand hand);
  static bool IsButtonDown(XRHand hand, XRButton button);
  static bool WasPressed(XRHand hand, XRButton button);
  static bool WasReleased(XRHand hand, XRButton button);
  static bool IsTouched(XRHand hand, XRTouch touch);

  // ---- Hands and fingers ----
  static bool IsHandTracked(XRHand hand);
  static bool HasHandJoints(XRHand hand); // tracked, or posed from a controller for a hand model
  static XRPose GetJoint(XRHand hand, XRHandJoint joint);
  static float GetJointRadius(XRHand hand, XRHandJoint joint);
  static float GetPinch(XRHand hand); // thumb and index together: 1
  static float GetFist(XRHand hand);  // fingers curled: 1
  static float GetFingerCurl(XRHand hand, XRFinger finger);  // 0 straight .. 1 curled
  static float GetFingerPinch(XRHand hand, XRFinger finger); // the thumb's tip on that fingertip: 1
  static XRGesture GetGesture(XRHand hand);
  static XRGesture GetPreviousGesture(XRHand hand); // (last frame's)
  static bool IsPinching(XRHand hand, XRFinger finger);
  static bool WasPinching(XRHand hand, XRFinger finger); // (last frame)

  // ---- Haptics: amplitude 0..1, duration in seconds (controllers only) ----
  static void Vibrate(XRHand hand, float amplitude, float duration);

  // ---- Touch-only UI ----
  // World-space UI under `root` used like a touch screen: fingertips (or a controller's tip) press
  // it, but lasers pass it by: no pointing, no clicks.
  static void SetTouchOnly(UUID root, bool touchOnly);
  static bool IsTouchOnly(UUID object); // (it, or one above it)

  // ---- Grabbing ----
  static UUID GetHeld(XRHand hand); // the object a hand holds (0: none)
  // Puts an XR Grabbable into a free hand, wherever it is (drawn from a holster, summoned): held
  // by `anchor` (one of its XR Grab Anchors), or with none given by the firmest anchor that hand
  // may use (its centre, with no anchors). It stays in the hand while the grip is squeezed, as if
  // grabbed. False: XR isn't running, the hand holds something, it's held, or it's someone else's.
  static bool Grab(const Entity &grabbable, XRHand hand, UUID anchor = 0);
  // How firmly a held grabbable is held: its anchor's strength (with two hands, the firmer, and
  // Moderate counts as Strong); Strong if it's held by its centre or not held.
  static XRGripStrength GetGripStrength(const Entity &grabbable);

  // ---- The player's size ----
  // The person in the headset measured against an avatar as made (one with an XR Avatar following
  // this headset, posed at least once): `scale`, their size over its, from how high their eyes
  // are over the rig's floor (standing up straight); and, when they hold their arms straight out
  // to the sides (a T: hands at shoulder height, as far apart as they go), `armScale`, their arms
  // over its once scaled, and `arms` true. Give them to the avatar (its Tracking.Scale and
  // ArmScale) to size it. False: no headset pose, or no such avatar.
  static bool MeasureAvatar(const Entity &avatar, float &scale, float &armScale, bool &arms);

  // ---- Passthrough (the room behind the game) ----
  static void SetPassthrough(bool on);
  static bool IsPassthroughWanted();
  static XRPassthroughMode GetPassthroughAvailable(); // the best the headset has (None: it can't)
  static XRPassthroughMode GetPassthroughMode();      // what's showing now
  static XRDevice GetDevice(); // the headset the project targets (Settings > XR > Device)

  // ---- Places in the room that last between runs ----
  // Kept as the headset's own spatial anchors where it has them (Quest), which stay put in the
  // real room; otherwise as a pose in the room's stage space. Either way written to disk with the
  // game (~/.local/share/CatEngine/<game>/xr_anchors.txt). Poses are rig-relative.
  static void SaveAnchor(const std::string &name, const XRPose &pose);
  static bool GetAnchor(const std::string &name, XRPose &pose);
  static bool HasAnchor(const std::string &name);
  static void EraseAnchor(const std::string &name);
  static bool IsAnchored(const std::string &name); // held by a headset anchor now
  static XRPersistence GetPersistence();

  // ---- The simulator, driven by scripts and tests (wins over the keyboard until released) ----
  static void SimulateHead(const XRPose &pose);
  static void SimulateHand(XRHand hand, const XRPose &grip, const XRPose &aim);
  static void SimulateTrigger(XRHand hand, float value);
  static void SimulateGrip(XRHand hand, float value);
  static void SimulateThumbstick(XRHand hand, const glm::vec2 &value);
  static void SimulateButton(XRHand hand, XRButton button, bool down);
  // A tracked hand instead of a controller, its fingers' curls (thumb, index, middle, ring,
  // little: 0 straight .. 1 curled); `pinch` brings the thumb's tip and `pinchFinger`'s together.
  static void SimulateHandTracking(XRHand hand, bool tracked, const std::array<float, 5> &curls, float pinch,
                                   XRFinger pinchFinger);
  static void ReleaseSimulator();
};

} // namespace CatEngine
