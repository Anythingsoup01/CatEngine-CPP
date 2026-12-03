#pragma once

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <cstddef>
#include <cstdint>

namespace CatEngine {

// The values below are shared with the script core (CatScriptCore/XR/XR.h): their numbers are
// part of the script API.

enum class XRHand : int32_t { Left = 0, Right = 1 };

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

// The headset the project is made for (Settings > XR > Device). It decides which of the headset's
// own features are asked of the runtime: a Standard HMD gets plain OpenXR (head, controllers,
// hand tracking where the runtime has it), no passthrough, no spatial anchors.
enum class XRDevice : int32_t {
  StandardHMD = 0,
  Quest2, // passthrough (black and white), spatial anchors, hand tracking
  Quest3, // passthrough (colour), spatial anchors, hand tracking
  Count
};

// How the headset shows the room behind the game.
enum class XRPassthroughMode : int32_t {
  None = 0,   // it can't (or passthrough is off)
  Layer,      // Meta's passthrough layer (XR_FB_passthrough: Quest, native or through WiVRn)
  AlphaBlend, // the runtime blends the game over the cameras by its alpha (WiVRn and others)
  ChromaKey   // the background is a key colour the streamer replaces with the cameras (ALVR)
};

// How saved places last between runs.
enum class XRPersistence : int32_t {
  None = 0,      // a seated / local space: places last only while the game runs
  RoomSpace,     // the room's stage space (the guardian / chaperone): saved with the game
  SpatialAnchor  // the headset's own spatial anchors (XR_FB_spatial_entity), tied to the real room
};

// A tracked pose: relative to the XR Rig (its tracking space) unless said otherwise, in metres.
struct XRPose {
  glm::vec3 Position{0.0f};
  glm::quat Rotation{1.0f, 0.0f, 0.0f, 0.0f};
  bool Valid = false; // (tracking lost, or nothing there)
};

inline XRPose MakeXRPose(const glm::vec3 &position, const glm::quat &rotation, bool valid = true) {
  return {position, glm::normalize(rotation), valid};
}

const char *XRDeviceName(XRDevice device);              // "Standard HMD", "Quest 2", "Quest 3"
XRDevice XRDeviceFromName(const char *name);            // (unknown: a Standard HMD)
const char *XRPassthroughModeName(XRPassthroughMode m); // "Off", "Passthrough Layer"...
const char *XRPersistenceName(XRPersistence p);         // "None (seated space)"...
const char *XRGestureName(XRGesture g);                 // "Thumbs Up"...

// How firmly a hand holds what it has by a grab anchor:
//   Strong    a made handle (a sword's grip, an axe's haft): it stays in the hand however hard
//             it's swung or knocked, put back in the hand if it's caught on something.
//   Moderate  somewhere that can be held but isn't the handle (a hilt, a cross guard): with one
//             hand it's looser, and it's knocked out of the hand when caught; held with both
//             hands (the other on any anchor), it counts as Strong.
//   Weak      not meant to be held (a bare blade): loose, and it slips out at half the strain.
enum class XRGripStrength : int32_t { Strong = 0, Moderate = 1, Weak = 2 };

} // namespace CatEngine
