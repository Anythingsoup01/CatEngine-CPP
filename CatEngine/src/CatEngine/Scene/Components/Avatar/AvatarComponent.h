#pragma once

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <array>
#include <cstdint>
#include <string>

namespace CatEngine {

// The bones a full-body avatar is posed by, found by name among the avatar's descendants.
enum class AvatarBone : uint8_t {
  Hips = 0, Chest, Head,
  LeftUpperArm, LeftLowerArm, LeftHand,
  RightUpperArm, RightLowerArm, RightHand,
  LeftUpperLeg, LeftLowerLeg, LeftFoot,
  RightUpperLeg, RightLowerLeg, RightFoot,
  Count
};
const char *AvatarBoneName(AvatarBone bone); // ("Hips", "LeftUpperArm"...: the default names too)

// The tracked points an avatar follows, relative to the avatar (its own space: position, rotation).
struct AvatarTracking {
  glm::vec3 HeadPosition{0.0f}, LeftPosition{0.0f}, RightPosition{0.0f};
  glm::quat HeadRotation{1, 0, 0, 0}, LeftRotation{1, 0, 0, 0}, RightRotation{1, 0, 0, 0};
  float LeftGrip = 0.0f, RightGrip = 0.0f; // 0 open .. 1 closed
  // The thumb and index finger on their own (a point, a thumbs-up): 0 straight .. 1 closed;
  // below 0, as the grip.
  float LeftThumb = -1.0f, RightThumb = -1.0f, LeftIndex = -1.0f, RightIndex = -1.0f;
  // The tracked person's size against the avatar as made: all of them (1: as made), and their
  // arms on top of that (1: in proportion). The body is scaled to it, so its head and hands are
  // where theirs are. (Sent with the rest, so everyone sees the same body.)
  float Scale = 1.0f, ArmScale = 1.0f;
};

// ---------------------------------------------------------------------------------------------
// A full-body avatar posed from three tracked points (a headset and two hands) while the game
// runs: the head where the head is, arms reaching the hands (elbows bending out and down), the
// spine leaning to follow, legs stepping to stay under the body, and fingers closing as far as
// the grip says until they touch what's held (the physics world's colliders).
//
// The avatar is this object's descendants, posed by their transforms: any object can be a bone
// (a mesh part on each, say), named as below. It's made facing -Z, standing on its own origin;
// whatever pose it's made in is the pose it starts from (a T-pose or arms down both work).
// Fingers are a hand's children whose names start with FingerPrefix, each going on through its
// first such child (Finger1 > Finger2 > Finger3). One with "Thumb" or "Index" in its name
// (FingerThumb1, FingerIndex1) follows that finger on its own: pointing, a thumbs-up.
//
// Tracking comes from a script (Avatar.SetTracking: an XR rig's head and hands, say). With a
// Network Object on it, whoever controls the avatar sends its tracking to everyone else, who pose
// it the same way. Until there's tracking, it stands as it was made.
// ---------------------------------------------------------------------------------------------
struct AvatarComponent {
  std::array<std::string, (size_t)AvatarBone::Count> Bones; // names (empty: the default)
  std::string FingerPrefix = "Finger";

  float StepDistance = 0.25f;  // a foot steps when it's this far from under the body (metres, the avatar's scale)
  float StepDuration = 0.3f;   // seconds a step takes
  float StepHeight = 0.08f;    // how high a foot lifts
  float BodyTurnAngle = 45.0f; // degrees the head may turn before the body follows
  float MaxFingerCurl = 80.0f; // degrees each finger joint bends at full grip
  glm::vec3 PalmDirection{0.0f, -1.0f, 0.0f}; // the way the right palm faces as made (the left mirrors it)
  glm::vec3 ElbowDirection{0.4f, -1.0f, 0.3f}; // the way the right elbow points (the left mirrors it)

  bool EditDirty = false;
  bool PrefabDirty = false;

  // While playing (not saved): what it follows.
  AvatarTracking Tracking;
  bool Tracked = false; // (set once tracking has come, from a script or the network)
  float AppliedScale = 1.0f, AppliedArmScale = 1.0f; // (the size its bones were last given: Tracking's)

  const std::string &BoneName(AvatarBone bone) const;
};

} // namespace CatEngine
