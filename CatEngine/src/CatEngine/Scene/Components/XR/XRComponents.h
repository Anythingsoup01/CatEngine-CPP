#pragma once

#include "CatEngine/XR/XRTypes.h"

#include <glm/glm.hpp>

#include <cstdint>

namespace CatEngine {

// ---------------------------------------------------------------------------------------------
// The player's tracked space, in virtual reality (OpenXR: SteamVR, Monado, WiVRn, a Quest's own).
// Put it on the object that stands for the play area's floor (move it to move the player), with
// these children:
//   Head         a Camera: follows the headset (and is what the desktop window shows)
//   Left Hand    optional: follows the left controller or tracked hand (shown as a controller)
//   Right Hand   optional: the right one
// Create > XR > XR Rig makes one with hand models (XR Hand Model) besides.
//
// It finds the headset by itself: while there's none, or it's switched off mid-game, it keeps
// looking and picks it up when it appears. Meanwhile the game plays on the desktop, or with the
// simulator (keyboard and mouse) when that's on. Needs the Vulkan renderer for a headset; the
// simulator works anywhere. One rig runs at a time (the first found). A dedicated server
// (headless) leaves it as made.
// ---------------------------------------------------------------------------------------------
enum class XRSimulatorMode : int32_t { Off = 0, WhenNoHeadset = 1, Always = 2 };

struct XRRigComponent {
  float ResolutionScale = 1.0f;   // of the headset's recommended size per eye
  float NearClip = 0.05f;
  float FarClip = 1000.0f;
  bool StandingSpace = true;      // the floor at the rig (room scale); off: the head at the rig (seated)
  bool HandTracking = true;       // tracked hands, where the runtime has them
  bool ShowHandJoints = false;    // draws tracked hands' joints (lines and points)
  // Hand models posed from the controllers' trigger, grip and thumb (off: the controllers show as
  // the Left / Right Hand objects).
  bool HandModelsWithControllers = false;
  XRSimulatorMode Simulator = XRSimulatorMode::WhenNoHeadset;
  float SimulatedHeight = 1.65f;  // the simulated head above the rig (metres)
  bool Passthrough = false;       // start with the room showing behind the game (XR::SetPassthrough)
  // With no passthrough of its own (SteamVR), the background shows this colour for a streamer to
  // replace with the cameras: ALVR's RGB chroma key passthrough (green by default). Keep it out of
  // the game's own colours.
  bool ChromaKeyPassthrough = true;
  glm::vec3 ChromaKeyColor{0.0f, 1.0f, 0.0f};
  // The hands are solid: they stop at colliders (not triggers, not loose dynamic objects) instead
  // of passing through, and reach no further than ArmLength from the shoulders. Everything that
  // goes by the hands (grabbing, held things, hand models, scripts) has them where they stopped.
  bool PhysicalHands = false;
  float ArmLength = 0.75f;        // a shoulder to the hand's hold (metres)
  float HandRadius = 0.04f;       // the hand's size, as it meets things (metres)
  // The interaction layers the hands stop at (Project Settings > Layers): leave out what a held
  // weapon should go into (creatures, say), so the hand follows it in.
  uint32_t HandLayers = 0xFFFFFFFFu;

  bool EditDirty = false;
  bool PrefabDirty = false;
};

// Something the player can pick up: close a hand on it (the grip, or a fist with tracked hands)
// and it follows that hand; let go and it drops, thrown with the hand's speed when it has a
// Rigidbody 3D.
//
// Networked: give it a Network Object (Owner authority, Transferable). A player who grabs it takes
// it from the server and gives it back on letting go (a throw carries on there), so everyone sees
// it move and it stays where it was left. Something another player holds can't be taken.
// A place to take hold of the XR Grabbable it's on (on the grabbable's object or under it). A
// hand reaching for the grabbable takes the nearest anchor in reach and the object snaps into the
// hand there: the anchor's own axes onto the hand's grip (-Z through the fist, +Y up the back of
// the thumb, as an OpenXR grip pose). With a Length, the anchor is a handle along its Z axis
// (centred on it): the hand holds it wherever along it it closed. A second hand on another
// anchor, or on the same handle a hand's width from the first, holds it two-handed, steering it.
struct XRGrabAnchorComponent {
  XRGripStrength Strength = XRGripStrength::Strong;
  float Length = 0.0f;   // metres along Z (0: a point)
  float Radius = 0.06f;  // how near the hand must be (to the point, or anywhere along the handle)
  int32_t Hand = -1;     // only this hand (0 left, 1 right) takes it; -1 either

  bool EditDirty = false;
  bool PrefabDirty = false;
};

struct XRGrabbableComponent {
  float GrabRadius = 0.15f;     // metres from the hand to the object's centre (with no anchors)
  bool KeepOffset = true;       // held where it was grabbed (off: snapped into the hand)
  float ThrowMultiplier = 1.0f; // on the hand's speed when let go
  bool Haptics = true;
  // Physical: held, it's pushed after the hand (its Rigidbody 3D made dynamic while it's held), so
  // it collides: stopped by walls, knocked aside by other things, bouncing off what it hits. Past
  // BreakDistance from the hand (caught on something) it's put back in the hand.
  bool Physical = false;
  float BreakDistance = 0.6f;

  bool EditDirty = false;
  bool PrefabDirty = false;

  // While playing (not saved)
  int32_t HeldBy = -1;          // the hand holding it (0 left, 1 right)
  bool Taken = false;           // (ownership asked of the server)
  // Pinned by a script: still held, but the hand doesn't move it (the script places it: a blade
  // stuck in something, say); a physical one holds still (kinematic) meanwhile.
  bool Pinned = false;
  int32_t HeldBodyType = -1;    // (a physical one's body type before it was picked up)
  glm::vec3 OffsetPosition{0.0f};
  glm::vec4 OffsetRotation{0.0f, 0.0f, 0.0f, 1.0f}; // (a quaternion: x y z w)
  // Held by anchors: each hand's (by hand, 0 left 1 right; 0 none) and where along it (metres
  // from its centre, along its Z). SecondHand: the other hand on it too (-1: one hand).
  uint64_t Anchor[2]{0, 0};
  float Along[2]{0.0f, 0.0f};
  int32_t SecondHand = -1;
  // A physical one touching nothing goes exactly where the hand has it: where that was last frame
  // (its velocity is the hand's). Tracking: set since it was picked up.
  glm::vec3 LastTarget{0.0f};
  glm::vec4 LastTargetRotation{0.0f, 0.0f, 0.0f, 1.0f}; // (x y z w)
  bool Tracking = false;
  // Seconds it has touched nothing (it goes back to the hand's exact pose only after a moment
  // of that: a contact flickering on and off doesn't make it jump between the two).
  float Untouched = 1.0f;
};

// Moving around: put it on the XR Rig (it moves the rig).
//   Walk      the move hand's thumbstick, the way the head faces
//   Turn      the other thumbstick left / right: in steps (snap) or smoothly, around the head
//   Teleport  the other thumbstick forward: aim the arc, let go to jump there (onto ground physics
//             can hit and that's flat enough)
enum class XRTurnMode : int32_t { Snap = 0, Smooth = 1, Off = 2 };

struct XRLocomotionComponent {
  bool Walk = true;
  float MoveSpeed = 2.0f;       // metres a second
  int32_t MoveHand = 0;         // 0 left, 1 right (the other hand turns and teleports)
  XRTurnMode TurnMode = XRTurnMode::Snap;
  float SnapAngle = 45.0f;      // degrees
  float TurnSpeed = 120.0f;     // degrees a second (smooth)
  bool Teleport = true;
  float TeleportReach = 8.0f;   // the arc's launch speed: how far it carries
  float MaxGroundSlope = 40.0f; // degrees: steeper isn't somewhere to stand
  // Walking follows the ground (hills, steps up to StepHeight), falls off edges, and stops at
  // walls (colliders steeper than MaxGroundSlope). Off: walking stays on the rig's own level.
  bool FollowGround = true;
  float StepHeight = 0.35f;     // metres: higher than this is a wall

  bool EditDirty = false;
  bool PrefabDirty = false;

  // While playing (not saved)
  bool SnapReady = true, Aiming = false, TargetValid = false;
  glm::vec3 Target{0.0f};
  float FallSpeed = 0.0f; // (metres a second, while over nothing)
};

// Uses world-space UI with your hands. Put it on the XR Rig. The scene needs an Event System, and
// the UI a World Space canvas.
//   Touch   a fingertip (or a controller's tip) on a panel presses it; keep touching and move to
//           drag (sliders, scrollbars, a web page); lift to let go.
//   Point   a laser from a controller (or a tracked hand); the trigger (or a pinch) clicks, drags,
//           opens dropdowns: anything the mouse does.
// A touching hand wins over pointing. UI made touch-only (XR::SetTouchOnly) takes only touch:
// lasers stop short of it.
struct XRUIPointerComponent {
  int32_t Hand = 2;              // 0 left, 1 right, 2 whichever last pulled its trigger
  float MaxDistance = 10.0f;     // metres
  float IdleLength = 0.4f;       // the laser's length when it isn't on any UI
  bool ShowLaser = true;
  bool Haptics = true;           // a tick when it moves onto something, a bump on a click
  bool Touch = true;             // fingertips press what they touch
  float TouchHover = 0.05f;      // a fingertip this close (metres) points at what's in front of it
  float TouchPress = 0.006f;     // and presses from this close (or past the surface)
  float TouchRelease = 0.016f;   // and lets go once this far back out

  bool EditDirty = false;
  bool PrefabDirty = false;

  // While playing (not saved)
  int32_t PointingHand = 1;     // (the hand the laser is on)
  uint64_t LastHit = 0;
  int32_t Touching = -1;         // the hand whose fingertip has the pointer
  bool TouchDown = false;
};

// A hand that follows the tracked hand finger by finger (or, with the rig's Hand Models With
// Controllers, the controller's trigger, grip and thumb): a palm, bones and joints drawn from
// primitives. Put it on an object under the XR Rig (its render layers are the hand's). Shown only
// while the hand is there to show.
struct XRHandModelComponent {
  int32_t Hand = -1;               // 0 left, 1 right, -1 from the object's name ("Left" / "Right")
  glm::vec4 Color{0.93f, 0.8f, 0.69f, 1.0f};
  float Thickness = 0.018f;        // the fingers' least width (metres): they're as wide as the knuckles are apart
  float PalmThickness = 0.02f;

  bool EditDirty = false;
  bool PrefabDirty = false;
};

// Puts the player in their own full-body avatar: on an object with an Avatar component, it
// follows this headset and hands each frame. The avatar stands under the head on the rig's floor,
// its head where the headset is, its hands on the controllers (or tracked hands), its fingers
// closing with the grip.
//
// Networked (a Network Object on the avatar, owned by its player): only the owner's copy follows
// this headset; everyone else sees the owner's body, sent by the engine. A server never drives one.
// The player's own head goes on a render layer the rig's Head camera leaves out, so the headset
// doesn't see the inside of it; a mirror (a RenderTexture drawing every layer) still shows it.
// The rig's own hands are hidden while the avatar's are there.
struct XRAvatarComponent {
  int32_t OwnHeadRenderLayer = 31;          // render layer (1..31) for your own head: the rig's camera skips it
  bool HideRigHands = true;                 // the rig's hands and hand models out of sight
  glm::vec3 HeadOffset{0.0f, -0.1f, 0.09f}; // the head bone from the eyes, in the head's space (+Z behind)
  // The hand bone (the wrist) from where the hand holds, in the hand's turned space below (+Z
  // toward the wrist), and the right hand's turn in degrees (the left mirrors it). A controller's
  // grip runs through the fist, and the avatar's hand is made with its fingers along -Z: turned
  // -90 about X, the fingers run across the grip and close around it.
  glm::vec3 HandOffset{0.0f, 0.0f, 0.08f};
  glm::vec3 HandRotation{-90.0f, 0.0f, 0.0f};

  bool EditDirty = false;
  bool PrefabDirty = false;

  // While playing (not saved)
  bool Driving = false;     // (this copy follows the headset: our head and the rig's hands hidden)
  uint32_t HiddenMask = 0;  // (the bit taken off the rig camera's culling mask)
  glm::vec3 LastPosition[2]{glm::vec3(0.0f), glm::vec3(0.0f)}; // (each hand's last tracked pose, world)
  glm::vec4 LastRotation[2]{glm::vec4(0, 0, 0, 1), glm::vec4(0, 0, 0, 1)};
  bool LastValid[2]{false, false};
};

} // namespace CatEngine
