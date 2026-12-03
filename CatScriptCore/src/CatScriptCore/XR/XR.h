#pragma once

#include "CatScriptCore/InternalCalls/InternalCalls.h"
#include "CatScriptCore/Scene/Component/Object.h"
#include "CatScriptCore/Types/Vector.h"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>

// ---------------------------------------------------------------------------------------------
// Virtual reality, built into the engine (API 18): the headset, controllers and hands. The scene's
// XR Rig runs it (Create > XR > XR Rig); the XR components grab, move, point at UI and drive the
// player's avatar by themselves. Scripts read and drive it from here:
//
//   if (XR::IsActive()) {
//     XRPose aim = XR::ToWorld(XR::GetAimPose(XRHand::Right));
//     if (XR::WasPressed(XRHand::Right, XRButton::Trigger)) Shoot(aim);
//     CatEngine::Vector2 move = XR::GetThumbstick(XRHand::Left);
//     if (XR::IsHandTracked(XRHand::Left) && XR::GetPinch(XRHand::Left) > 0.9f) Select();
//     XR::Vibrate(XRHand::Right, 0.5f, 0.1f);
//   }
//
// Poses are relative to the rig (its tracking space), in metres; XR::ToWorld puts them in the
// world. Rotations are quaternions (X Y Z, A = w). Hand-tracked hands report their pinch as the
// trigger and a closed fist as the grip, so the same code works with either.
// ---------------------------------------------------------------------------------------------

enum class XRHand : int32_t { Left = 0, Right = 1 };
// How firmly a hand holds a grabbable by an XR Grab Anchor:
//   Strong    a made handle: it stays in the hand, put back in it if caught on something
//   Moderate  a hilt or cross guard: looser one-handed, knocked out of the hand when caught;
//             with both hands on it, Strong
//   Weak      a bare blade: loose, and it slips out at half the strain
enum class XRGripStrength : int32_t { Strong = 0, Moderate = 1, Weak = 2 };

// Buttons; Trigger and Grip count as pressed past a threshold (with a little hysteresis).
enum class XRButton : int32_t { Primary = 0, Secondary, Menu, ThumbstickClick, Trigger, Grip, Count };
// What a finger rests on (controllers that sense touch).
enum class XRTouch : int32_t { Trigger = 0, Thumbstick, Primary, Secondary, Count };

// Where a hand's input comes from.
enum class XRInputSource : int32_t { None = 0, Controller, HandTracking, Simulated };

// The hand-tracking joints (OpenXR's order).
enum class XRHandJoint : int32_t {
  Palm = 0, Wrist,
  ThumbMetacarpal, ThumbProximal, ThumbDistal, ThumbTip,
  IndexMetacarpal, IndexProximal, IndexIntermediate, IndexDistal, IndexTip,
  MiddleMetacarpal, MiddleProximal, MiddleIntermediate, MiddleDistal, MiddleTip,
  RingMetacarpal, RingProximal, RingIntermediate, RingDistal, RingTip,
  LittleMetacarpal, LittleProximal, LittleIntermediate, LittleDistal, LittleTip,
  Count
};

enum class XRFinger : int32_t { Thumb = 0, Index, Middle, Ring, Little, Count };

// Hand shapes, from tracked fingers (hand tracking, or the simulator's tracked hands).
enum class XRGesture : int32_t {
  None = 0,
  Open,        // every finger straight
  Fist,        // the four fingers curled
  Point,       // the index straight, the rest curled (the thumb too)
  Peace,       // index and middle straight, ring and little curled
  ThumbsUp,    // a fist with the thumb straight and pointing up
  Pinch,       // thumb and index tips together
  OK,          // pinching (index), the other three fingers straight
  MiddlePinch, // thumb and middle tips together
  RingPinch,   // thumb and ring tips together
  LittlePinch, // thumb and little tips together
  Gun,         // thumb and index straight (an L), the rest curled
  Three,       // index, middle and ring straight, little curled
  Four,        // the four fingers straight, the thumb tucked in
  Horns,       // index and little straight, middle and ring curled
  CallMe,      // thumb and little straight, the rest curled
  Count
};

struct XRPose {
  CatEngine::Vector3 Position{0.0f, 0.0f, 0.0f};
  CatEngine::Vector4 Rotation{0.0f, 0.0f, 0.0f, 1.0f}; // quaternion: X Y Z, A = w
  bool Valid = false;                                    // (tracking lost, or nothing there)
};

// The headset the project is made for (Settings > XR > Device). It decides which of the headset's
// own features are asked for: a Standard HMD gets plain OpenXR (head, controllers, hand tracking
// where the runtime has it), no passthrough, no spatial anchors.
enum class XRDevice : int32_t {
  StandardHMD = 0,
  Quest2, // passthrough (black and white), spatial anchors, hand tracking
  Quest3, // passthrough (colour), spatial anchors, hand tracking
};

// How the headset shows the room behind the game (XR::GetPassthroughMode).
enum class XRPassthroughMode : int32_t {
  None = 0,   // it can't (or passthrough is off)
  Layer,      // Meta's passthrough layer (XR_FB_passthrough: Quest, native or through WiVRn)
  AlphaBlend, // the runtime blends the game over the cameras by its alpha
  ChromaKey,  // a key colour a streamer swaps for the cameras (ALVR)
};

// How long saved places last (XRAnchors).
enum class XRPersistence : int32_t {
  None = 0,  // seated space: nothing ties the rig to the room
  RoomSpace, // the room's stage space: as long as the guardian / chaperone stays the same
  Anchors,   // the headset's spatial anchors: they stay put in the real room
};

// Pose maths for scripts (glm and the script types).
namespace XRDetail {
inline glm::vec3 V(const CatEngine::Vector3 &v) { return {v.X, v.Y, v.Z}; }
inline CatEngine::Vector3 V(const glm::vec3 &v) { return {v.x, v.y, v.z}; }
inline glm::quat Q(const CatEngine::Vector4 &q) { return glm::quat(q.A, q.X, q.Y, q.Z); }
inline CatEngine::Vector4 Q(const glm::quat &q) { return {q.x, q.y, q.z, q.w}; }
inline XRPose MakePose(const glm::vec3 &p, const glm::quat &q, bool valid = true) { return {V(p), Q(glm::normalize(q)), valid}; }
// The rig's place in the world (poses are relative to it). False without a rig.
inline bool RigTransform(glm::vec3 &position, glm::quat &rotation) {
  CatEngine::Vector3 p;
  CatEngine::Vector4 q;
  if (!XR_GetRigTransform(&p, &q))
    return false;
  position = V(p);
  rotation = Q(q);
  return true;
}
} // namespace XRDetail

struct XR {
  static bool IsRunning() { return XR_GetFlags() & 1; }   // a headset is showing the game
  static bool IsSimulated() { return XR_GetFlags() & 2; } // the simulator stands in for one
  static bool IsActive() { return XR_GetFlags() & 3; }    // either: there's XR input
  static bool IsFocused() { return XR_GetFlags() & 4; }
  static std::string GetRuntimeName() { return XR_GetName(0); }
  static std::string GetSystemName() { return XR_GetName(1); }
  static CatEngine::Object GetRig() { return CatEngine::Object(XR_GetRig()); } // the XR Rig's object

  // ---- Poses ----
  static XRPose GetHeadPose() { return Pose(0, 0, 0); }
  static XRPose GetHandPose(XRHand hand) { return Pose(1, (int32_t)hand, 0); } // where the hand holds
  static XRPose GetAimPose(XRHand hand) { return Pose(2, (int32_t)hand, 0); }  // the pointing ray (-Z forward)
  static XRPose ToWorld(const XRPose &pose) {
    XRPose out;
    XR_ToWorld(&pose, &out);
    return out;
  }
  static CatEngine::Vector3 GetHandVelocity(XRHand hand) { // world, m/s
    CatEngine::Vector3 v{0.0f, 0.0f, 0.0f};
    XR_GetHandVelocity((int32_t)hand, &v);
    return v;
  }

  // ---- Controllers ----
  static XRInputSource GetInputSource(XRHand hand) { return (XRInputSource)XR_GetHandInt((int32_t)hand, 0, 0); }
  static bool IsControllerConnected(XRHand hand) { return GetInputSource(hand) == XRInputSource::Controller; }
  static std::string GetControllerProfile(XRHand hand) { return XR_GetControllerProfile((int32_t)hand); }
  static float GetTrigger(XRHand hand) { return XR_GetHandFloat((int32_t)hand, 0, 0); } // 0..1
  static float GetGrip(XRHand hand) { return XR_GetHandFloat((int32_t)hand, 1, 0); }    // 0..1
  static CatEngine::Vector2 GetThumbstick(XRHand hand) {
    CatEngine::Vector2 v{0.0f, 0.0f};
    XR_GetThumbstick((int32_t)hand, &v);
    return v;
  }
  static bool IsButtonDown(XRHand hand, XRButton b) { return XR_GetButton((int32_t)hand, (int32_t)b, 0); }
  static bool WasPressed(XRHand hand, XRButton b) { return IsButtonDown(hand, b) && !XR_GetButton((int32_t)hand, (int32_t)b, 1); }
  static bool WasReleased(XRHand hand, XRButton b) { return !IsButtonDown(hand, b) && XR_GetButton((int32_t)hand, (int32_t)b, 1); }
  static bool IsTouched(XRHand hand, XRTouch t) { return XR_GetButton((int32_t)hand, (int32_t)t, 2); }

  // ---- Hand tracking ----
  static bool IsHandTracked(XRHand hand) { return XR_GetHandInt((int32_t)hand, 1, 0) != 0; }
  // Joints to show: tracked, or posed from a controller (the rig's Hand Models With Controllers).
  static bool HasHandJoints(XRHand hand) { return XR_GetHandInt((int32_t)hand, 2, 0) != 0; }
  static XRPose GetJoint(XRHand hand, XRHandJoint joint) { return Pose(3, (int32_t)hand, (int32_t)joint); }
  static float GetJointRadius(XRHand hand, XRHandJoint joint) { return XR_GetHandFloat((int32_t)hand, 4, (int32_t)joint); }
  static float GetPinch(XRHand hand) { return XR_GetHandFloat((int32_t)hand, 2, 0); } // thumb and index together: 1
  static float GetFist(XRHand hand) { return XR_GetHandFloat((int32_t)hand, 3, 0); }  // fingers curled: 1

  // ---- Fingers and gestures (tracked hands) ----
  static float GetFingerCurl(XRHand hand, XRFinger f) { return XR_GetHandFloat((int32_t)hand, 5, (int32_t)f); } // 0 straight .. 1 curled
  static bool IsFingerExtended(XRHand hand, XRFinger f) { return IsHandTracked(hand) && GetFingerCurl(hand, f) < 0.35f; }
  static bool IsFingerCurled(XRHand hand, XRFinger f) { return IsHandTracked(hand) && GetFingerCurl(hand, f) > 0.6f; }
  // The thumb's tip against another fingertip: 1 touching (Index, Middle, Ring, Little).
  static float GetFingerPinch(XRHand hand, XRFinger f) { return XR_GetHandFloat((int32_t)hand, 6, (int32_t)f); }
  static XRGesture GetGesture(XRHand hand) { return (XRGesture)XR_GetHandInt((int32_t)hand, 3, 0); }
  static XRGesture GetPreviousGesture(XRHand hand) { return (XRGesture)XR_GetHandInt((int32_t)hand, 3, 1); }
  static bool IsGesture(XRHand hand, XRGesture g) { return GetGesture(hand) == g; }
  static bool GestureStarted(XRHand hand, XRGesture g) { return GetGesture(hand) == g && GetPreviousGesture(hand) != g; }
  static bool GestureEnded(XRHand hand, XRGesture g) { return GetGesture(hand) != g && GetPreviousGesture(hand) == g; }
  static const char *GestureName(XRGesture g) {
    static const char *names[] = {"None", "Open", "Fist", "Point", "Peace", "Thumbs Up", "Pinch", "OK", "Middle Pinch",
                                  "Ring Pinch", "Little Pinch", "Gun", "Three", "Four", "Horns", "Call Me"};
    static_assert(sizeof(names) / sizeof(names[0]) == (size_t)XRGesture::Count);
    return (size_t)g < (size_t)XRGesture::Count ? names[(size_t)g] : "?";
  }
  // Pinches, finger by finger: the thumb's tip held against Index, Middle, Ring or Little's.
  static bool IsPinching(XRHand hand, XRFinger f) { return XR_GetHandInt((int32_t)hand, 4, (int32_t)f) != 0; }
  static bool WasPinching(XRHand hand, XRFinger f) { return XR_GetHandInt((int32_t)hand, 5, (int32_t)f) != 0; }
  static bool PinchStarted(XRHand hand, XRFinger f) { return IsPinching(hand, f) && !WasPinching(hand, f); }
  static bool PinchEnded(XRHand hand, XRFinger f) { return !IsPinching(hand, f) && WasPinching(hand, f); }
  // The finger the thumb is pinching (the closest, if several), or XRFinger::Count for none.
  static XRFinger GetPinchingFinger(XRHand hand) {
    XRFinger best = XRFinger::Count;
    for (int32_t f = 1; f < (int32_t)XRFinger::Count; ++f)
      if (IsPinching(hand, (XRFinger)f) &&
          (best == XRFinger::Count || GetFingerPinch(hand, (XRFinger)f) > GetFingerPinch(hand, best)))
        best = (XRFinger)f;
    return best;
  }
  // The palm: its pose, and the way it faces (out of the palm), relative to the rig.
  static XRPose GetPalmPose(XRHand hand) { return GetJoint(hand, XRHandJoint::Palm); }
  static CatEngine::Vector3 GetPalmNormal(XRHand hand) {
    return XRDetail::V(XRDetail::Q(GetPalmPose(hand).Rotation) * glm::vec3(0.0f, -1.0f, 0.0f));
  }
  // The palm turned toward the head (a wrist menu's cue), within `degrees`.
  static bool IsPalmFacingHead(XRHand hand, float degrees = 45.0f) {
    if (!IsHandTracked(hand))
      return false;
    const glm::vec3 palm = XRDetail::V(GetPalmPose(hand).Position);
    const glm::vec3 toHead = glm::normalize(XRDetail::V(GetHeadPose().Position) - palm);
    return glm::dot(XRDetail::V(GetPalmNormal(hand)), toHead) > std::cos(glm::radians(degrees));
  }

  // ---- Haptics ----
  // amplitude 0..1, duration in seconds (controllers only).
  static void Vibrate(XRHand hand, float amplitude, float duration) { XR_Vibrate((int32_t)hand, amplitude, duration); }

  // ---- Touch-only UI ----
  // World-space UI under `root` used like a touch screen: fingertips (or a controller's tip) press
  // it through the XR UI Pointer, but lasers pass it by: no pointing, no clicks.
  static void SetTouchOnly(uint64_t root, bool touchOnly) { XR_SetTouchOnly(root, touchOnly); }
  static bool IsTouchOnly(uint64_t object) { return XR_IsTouchOnly(object); } // (it, or one above it)

  // ---- Grabbing (the XR Grabbable component) ----
  static uint64_t GetHeld(XRHand hand) { return XR_GetHeld((int32_t)hand); } // the object a hand holds (0: none)
  // Puts an XR Grabbable into a free hand wherever it is (drawn from a holster, summoned): held by
  // `anchor` (one of its XR Grab Anchors), or by the firmest anchor that hand may use. It stays
  // while the grip is squeezed, as if grabbed. False: no XR, the hand's full, it's held, or it's
  // someone else's. (API 22)
  static bool Grab(XRHand hand, uint64_t grabbable, uint64_t anchor = 0) { return XR_Grab((int32_t)hand, grabbable, anchor); }

  // ---- Passthrough (mixed reality: the room behind the game) ----
  // The rig shows the headset's cameras wherever the Head camera's background would be: Meta's
  // passthrough layer (Quest), the runtime's alpha blending (WiVRn...), or a key colour a streamer
  // swaps for the cameras (ALVR's chroma key passthrough; see the rig's Chroma Key Passthrough).
  static void SetPassthrough(bool on) { XR_SetPassthrough(on); }
  static bool IsPassthroughWanted() { return XR_GetFlags() & 8; }
  static bool IsPassthroughAvailable() { return XR_GetHandInt(0, 6, 0) != (int32_t)XRPassthroughMode::None; }
  static bool IsPassthroughOn() { return GetPassthroughMode() != XRPassthroughMode::None; }
  static XRPassthroughMode GetPassthroughMode() { return (XRPassthroughMode)XR_GetHandInt(0, 6, 1); }
  // The headset the project targets (Settings > XR > Device), and what that brings.
  static XRDevice GetDevice() { return (XRDevice)XR_GetHandInt(0, 7, 0); }
  static bool IsQuest() { return GetDevice() == XRDevice::Quest2 || GetDevice() == XRDevice::Quest3; }
  static const char *DeviceName(XRDevice d) {
    static const char *names[] = {"Standard HMD", "Quest 2", "Quest 3"};
    return (size_t)d < 3 ? names[(size_t)d] : "?";
  }
  // (from the project's setting; an unknown name is a Standard HMD)
  static XRDevice DeviceFromName(const std::string &name) {
    for (int32_t i = 0; i < 3; ++i)
      if (name == DeviceName((XRDevice)i))
        return (XRDevice)i;
    return XRDevice::StandardHMD;
  }
  static const char *PassthroughModeName(XRPassthroughMode m) {
    static const char *names[] = {"Off", "Passthrough Layer", "Alpha Blend", "Chroma Key"};
    return (size_t)m < 4 ? names[(size_t)m] : "?";
  }

private:
  static XRPose Pose(int32_t what, int32_t hand, int32_t joint) {
    XRPose pose;
    XR_GetPose(what, hand, joint, &pose);
    return pose;
  }
};

// ---------------------------------------------------------------------------------------------
// Places in the room that last between runs: a board on the real table, a menu by the door.
//
//   XRAnchors::Save("Table", XR::GetHandPose(XRHand::Right));   // rig-relative pose
//   XRPose table;
//   if (XRAnchors::Get("Table", table)) PlaceTable(XR::ToWorld(table));
//
// Kept as the headset's own spatial anchors where it has them (XR_FB_spatial_entity: Quest),
// which stay put in the real room even if the guardian is redrawn; otherwise as a pose in the
// room's stage space (the guardian / chaperone), which lasts while that stays the same. Either
// way they're written to disk with the game (~/.local/share/CatEngine/<game>/xr_anchors.txt).
// Needs the rig's Standing Space for anything but Spatial Anchors.
// ---------------------------------------------------------------------------------------------
struct XRAnchors {
  static void Save(const std::string &name, const XRPose &pose) { XRAnchors_Save(name.c_str(), &pose); }
  // Its rig-relative pose now; false if there's none by that name.
  static bool Get(const std::string &name, XRPose &pose) { return XRAnchors_Get(name.c_str(), &pose); }
  static bool Has(const std::string &name) { return XRAnchors_Query(name.c_str(), 0); }
  static void Erase(const std::string &name) { XRAnchors_Erase(name.c_str()); }
  // Whether it's held by a headset anchor now (false: the stage-space pose stands in).
  static bool IsAnchored(const std::string &name) { return XRAnchors_Query(name.c_str(), 1); }
  static XRPersistence GetPersistence() { return (XRPersistence)XR_GetHandInt(0, 8, 0); }
  static const char *PersistenceName(XRPersistence p) {
    static const char *names[] = {"None (seated space)", "Room space", "Spatial anchors"};
    return (size_t)p < 3 ? names[(size_t)p] : "?";
  }
};

// ---------------------------------------------------------------------------------------------
// The simulator: XR without a headset. With the XR Rig's Simulator set (to When No Headset or
// Always), the keyboard and mouse drive it:
//   hold the right mouse button + move   look around
//   left mouse button                    the right trigger (Shift: the left)
//   G / F                                the right / left grip
//   WASD                                 the left thumbstick (walking)
//   arrow keys                           the right thumbstick (turning, teleport up)
//   1 / 2                                the right controller's primary / secondary button
//   Tab                                  menu
//   H                                    tracked hands instead of controllers: the left mouse
//                                        button pinches (Shift: the left hand), G / F make a fist
// Scripts (and tests) can drive it too: anything set here wins over the keyboard until Release().
// ---------------------------------------------------------------------------------------------
struct XRSimulator {
  static void SetHeadPose(const XRPose &pose) { XRSimulator_SetPose(0, 0, &pose, &pose); }
  static void SetHandPose(XRHand hand, const XRPose &grip, const XRPose &aim) { XRSimulator_SetPose(1, (int32_t)hand, &grip, &aim); }
  static void SetTrigger(XRHand hand, float value) { XRSimulator_SetValue(0, (int32_t)hand, value, 0.0f); }
  static void SetGrip(XRHand hand, float value) { XRSimulator_SetValue(1, (int32_t)hand, value, 0.0f); }
  static void SetThumbstick(XRHand hand, CatEngine::Vector2 value) { XRSimulator_SetValue(2, (int32_t)hand, value.X, value.Y); }
  static void SetButton(XRHand hand, XRButton button, bool down) { XRSimulator_SetButton((int32_t)hand, (int32_t)button, down); }
  // A tracked hand instead of a controller, its fingers' curls (0 straight .. 1 curled: thumb,
  // index, middle, ring, little). Its joints are made to match, so gestures work as with real hands.
  // `pinch` brings the thumb's tip and `pinchFinger`'s together (1: touching).
  static void SetHandTracking(XRHand hand, bool tracked, std::array<float, 5> curls = {}, float pinch = 0.0f,
                              XRFinger pinchFinger = XRFinger::Index) {
    XRSimulator_SetHandTracking((int32_t)hand, tracked, curls.data(), pinch, (int32_t)pinchFinger);
  }
  static void Release() { XRSimulator_Release(); }
};

namespace CatEngine {

// ---- The XR components, as scripts see them (their settings are the inspector's) ----

// The player's tracked space (Create > XR > XR Rig).
struct XRRig {
  explicit operator bool() const { return m_EntityID != 0; }
  XRRig() = default;
  XRRig(uint64_t entityID) : m_EntityID(entityID) {}
  static constexpr const char *TypeName = "XRRig";
  uint64_t GetEntityID() const { return m_EntityID; }
  template <typename F> void ForEachField(F &&) const {}

private:
  uint64_t m_EntityID = 0;
};

// Something the player can pick up.
struct XRGrabbable {
  explicit operator bool() const { return m_EntityID != 0; }
  XRGrabbable() = default;
  XRGrabbable(uint64_t entityID) : m_EntityID(entityID) {}
  bool IsHeld() const { return XRGrabbable_GetHeldBy(m_EntityID) >= 0; }
  // The hand holding it (only while IsHeld).
  XRHand GetHand() const { return XRGrabbable_GetHeldBy(m_EntityID) == 1 ? XRHand::Right : XRHand::Left; }
  // Pinned while held: the hand doesn't move it, the script places it (a blade stuck in something,
  // say); a Physical one holds still meanwhile. Letting go unpins it. (API 20)
  Property<bool> pinned() const { return {m_EntityID, XRGrabbable_GetPinned, XRGrabbable_SetPinned}; }
  // Held in both hands: the second hand on it (only while IsTwoHanded; GetHand is the first). (API 21)
  bool IsTwoHanded() const { return XRGrabbable_GetSecondHand(m_EntityID) >= 0; }
  XRHand GetSecondHand() const { return XRGrabbable_GetSecondHand(m_EntityID) == 1 ? XRHand::Right : XRHand::Left; }
  // The XR Grab Anchor a hand holds it by (0: that hand doesn't, or holds it by its centre). (API 21)
  uint64_t GetAnchor(XRHand hand) const { return XRGrabbable_GetAnchor(m_EntityID, (int32_t)hand); }
  // How firmly it's held (see XRGripStrength): Strong when it isn't held. (API 21)
  XRGripStrength GetGripStrength() const { return (XRGripStrength)XRGrabbable_GetGripStrength(m_EntityID); }
  static constexpr const char *TypeName = "XRGrabbable";
  uint64_t GetEntityID() const { return m_EntityID; }
  template <typename F> void ForEachField(F &&) const {}

private:
  uint64_t m_EntityID = 0;
};

// A place to take hold of the XR Grabbable it's on (or under): the object snaps into the hand
// there, the anchor's -Z through the fist. With a length it's a handle along its Z. (API 21)
struct XRGrabAnchor {
  explicit operator bool() const { return m_EntityID != 0; }
  XRGrabAnchor() = default;
  XRGrabAnchor(uint64_t entityID) : m_EntityID(entityID) {}
  Property<int32_t> strength() const { return {m_EntityID, XRGrabAnchor_GetStrength, XRGrabAnchor_SetStrength}; } // XRGripStrength
  Property<float> length() const { return {m_EntityID, XRGrabAnchor_GetLength, XRGrabAnchor_SetLength}; }         // metres along Z (0: a point)
  Property<float> radius() const { return {m_EntityID, XRGrabAnchor_GetRadius, XRGrabAnchor_SetRadius}; }         // the reach to it
  Property<int32_t> hand() const { return {m_EntityID, XRGrabAnchor_GetHand, XRGrabAnchor_SetHand}; }             // -1 either, 0 left, 1 right
  static constexpr const char *TypeName = "XRGrabAnchor";
  uint64_t GetEntityID() const { return m_EntityID; }
  template <typename F> void ForEachField(F &&f) const {
    f("strength", strength());
    f("length", length());
    f("radius", radius());
    f("hand", hand());
  }

private:
  uint64_t m_EntityID = 0;
};

// How the thumbstick turns the rig: in steps of snapAngle, smoothly at turnSpeed, or not at all.
enum class XRTurnMode : int32_t { Snap = 0, Smooth = 1, Off = 2 };

// Walking, turning and teleporting (on the rig).
struct XRLocomotion {
  explicit operator bool() const { return m_EntityID != 0; }
  XRLocomotion() = default;
  XRLocomotion(uint64_t entityID) : m_EntityID(entityID) {}
  Property<float> moveSpeed() const { return {m_EntityID, XRLocomotion_GetMoveSpeed, XRLocomotion_SetMoveSpeed}; } // metres a second
  Property<int32_t> turnMode() const { return {m_EntityID, XRLocomotion_GetTurnMode, XRLocomotion_SetTurnMode}; }    // XRTurnMode
  Property<float> snapAngle() const { return {m_EntityID, XRLocomotion_GetSnapAngle, XRLocomotion_SetSnapAngle}; }   // degrees a step
  Property<float> turnSpeed() const { return {m_EntityID, XRLocomotion_GetTurnSpeed, XRLocomotion_SetTurnSpeed}; }   // degrees a second
  static constexpr const char *TypeName = "XRLocomotion";
  uint64_t GetEntityID() const { return m_EntityID; }
  template <typename F> void ForEachField(F &&) const {}

private:
  uint64_t m_EntityID = 0;
};

// Lasers and fingertips on world-space UI (on the rig).
struct XRUIPointer {
  explicit operator bool() const { return m_EntityID != 0; }
  XRUIPointer() = default;
  XRUIPointer(uint64_t entityID) : m_EntityID(entityID) {}
  static constexpr const char *TypeName = "XRUIPointer";
  uint64_t GetEntityID() const { return m_EntityID; }
  template <typename F> void ForEachField(F &&) const {}

private:
  uint64_t m_EntityID = 0;
};

// A hand drawn from the tracked hand's joints.
struct XRHandModel {
  explicit operator bool() const { return m_EntityID != 0; }
  XRHandModel() = default;
  XRHandModel(uint64_t entityID) : m_EntityID(entityID) {}
  static constexpr const char *TypeName = "XRHandModel";
  uint64_t GetEntityID() const { return m_EntityID; }
  template <typename F> void ForEachField(F &&) const {}

private:
  uint64_t m_EntityID = 0;
};

// The player's own full-body avatar, following this headset.
struct XRAvatar {
  explicit operator bool() const { return m_EntityID != 0; }
  XRAvatar() = default;
  XRAvatar(uint64_t entityID) : m_EntityID(entityID) {}
  // This copy follows this headset (the player's own, while XR runs).
  bool IsDriving() const { return XRAvatar_IsDriving(m_EntityID); }
  // The person in the headset measured against this avatar as made (once it follows the headset):
  // `scale` from how high their eyes are over the floor, standing up straight; and, holding their
  // arms straight out to the sides (a T, hands at shoulder height), `armScale` too, with `arms`
  // true. Pass them to Avatar::SetSize. False: no headset pose yet, or it isn't posed yet. (API 24)
  bool Measure(float &scale, float &armScale, bool &arms) const {
    return XRAvatar_Measure && XRAvatar_Measure(m_EntityID, &scale, &armScale, &arms);
  }
  static constexpr const char *TypeName = "XRAvatar";
  uint64_t GetEntityID() const { return m_EntityID; }
  template <typename F> void ForEachField(F &&) const {}

private:
  uint64_t m_EntityID = 0;
};

} // namespace CatEngine
