#pragma once

#include "CatScriptCore/InternalCalls/InternalCalls.h"

#include <cstdint>

namespace CatEngine {

// A full-body avatar (the Avatar component): its children posed as a body following three
// tracked points while the game runs. Give it the head and hands each frame; with a Network Object
// on it, whoever controls it sends them to everyone else, who see the same body. (API 17)
//
//   avatar.SetTracking(rig.Head, rig.LeftHand, rig.RightHand); // an XR rig's objects
//   avatar.SetGrip(XR::GetGrip(XRHand::Left), XR::GetGrip(XRHand::Right));
//
// A tracked head faces -Z; a tracked hand faces -Z with its palm in (fingers forward, as if
// holding a controller). Until it has tracking, it stands as it was made.
struct Avatar {
  explicit operator bool() const { return m_EntityID != 0; }
  Avatar() = default;
  Avatar(uint64_t entityID) : m_EntityID(entityID) {}

  // Where the head and hands are now: world positions and rotations (radians, as Transform's).
  void SetTracking(const Vector3 &headPosition, const Vector3 &headRotation, const Vector3 &leftPosition,
                   const Vector3 &leftRotation, const Vector3 &rightPosition, const Vector3 &rightRotation) const {
    Vector3 p[3] = {headPosition, leftPosition, rightPosition}, r[3] = {headRotation, leftRotation, rightRotation};
    Avatar_SetTracking(m_EntityID, p, r);
  }
  // The same from objects that follow them (where they are in the world); one that's missing
  // (an empty Object) leaves that point where it was.
  template <typename O> void SetTracking(const O &head, const O &leftHand, const O &rightHand) const {
    Avatar_SetTrackingFromObjects(m_EntityID, (uint64_t)head, (uint64_t)leftHand, (uint64_t)rightHand);
  }
  // How closed each hand is: 0 open .. 1 a fist (fingers stop at whatever they touch).
  void SetGrip(float left, float right) const { Avatar_SetGrip(m_EntityID, left, right); }
  bool IsTracked() const { return Avatar_IsTracked(m_EntityID); }

  // The size of the person it follows, against the body as made: all of them (1: as made) and
  // their arms on top of that (1: in proportion). The body is scaled to it (about its feet) and
  // its arms stretched, so its head and hands are where theirs are. Set it on the copy you
  // control: it goes to everyone with the tracking. (API 24)
  void SetSize(float scale, float armScale = 1.0f) const {
    if (Avatar_SetSize)
      Avatar_SetSize(m_EntityID, scale, armScale);
  }
  bool GetSize(float &scale, float &armScale) const { return Avatar_GetSize && Avatar_GetSize(m_EntityID, &scale, &armScale); }

  // Where its head (0) and hands (1 left, 2 right) are now, in the world: what its controller
  // sent, on every peer (a server checking what a player could reach). Rotation in radians;
  // grip 0..1 (hands). False until it has tracking. (API 19)
  enum class Point : int32_t { Head = 0, LeftHand = 1, RightHand = 2 };
  bool GetTracking(Point point, Vector3 &position, Vector3 &rotation, float *grip = nullptr) const {
    return Avatar_GetTracking && Avatar_GetTracking(m_EntityID, (int32_t)point, &position, &rotation, grip);
  }

  static constexpr const char *TypeName = "Avatar";
  uint64_t GetEntityID() const { return m_EntityID; }
  template <typename F> void ForEachField(F &&) const {}

private:
  uint64_t m_EntityID = 0;
};

} // namespace CatEngine
