#include "cepch.h" // IWYU pragma: keep

#include "CatEngine/XR/XR.h"
#include "CatEngine/XR/XRInternal.h"

#include "CatEngine/Animation/AvatarIK.h"
#include "CatEngine/AssetManager/AssetManager.h"
#include "CatEngine/Math/Math.h"
#include "CatEngine/Network/Network.h"
#include "CatEngine/Physics/Physics.h"
#include "CatEngine/Physics/PhysicsQueries.h"
#include "CatEngine/Renderer/Material.h"
#include "CatEngine/Renderer/Mesh.h"
#include "CatEngine/Scene/Components/Components.h"
#include "CatEngine/Scene/Entity.h"
#include "CatEngine/Scene/Scene.h"
#include "CatEngine/Scene/UI/EventSystem.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <vector>

// ---------------------------------------------------------------------------------------------
// The XR components' work each frame (XR::UpdateComponents, after the scene's scripts): grabbing
// (XRGrabbableComponent), moving the rig (XRLocomotionComponent), pointing at and touching UI
// (XRUIPointerComponent) and the player's own body (XRAvatarComponent). Hand models
// (XRHandModelComponent) are drawn from the hands' joints (XR::GetHandModelPieces).
// ---------------------------------------------------------------------------------------------

namespace CatEngine {

using namespace XRDetail;

namespace {

bool Active(Entity e) { return e && e.GetComponent<ObjectStateComponent>().Active; }

void WorldPose(Entity e, glm::vec3 &position, glm::quat &rotation) {
  glm::vec3 euler, scale;
  Math::DecomposeTransform(e.GetWorldTransform(), position, euler, scale);
  rotation = glm::quat(euler);
}

// Places an object in the world (its parent's space worked out), keeping its own scale.
void SetWorldPose(Entity e, const glm::vec3 &position, const glm::quat &rotation) {
  auto &tc = e.GetComponent<TransformComponent>();
  glm::mat4 parentWorld(1.0f);
  if (const UUID parent = e.GetComponent<RelationshipComponent>().Parent)
    if (Entity p = e.GetScene()->GetEntityByUUID(parent))
      parentWorld = p.GetWorldTransform();
  const glm::mat4 local = glm::inverse(parentWorld) * glm::translate(glm::mat4(1.0f), position) * glm::mat4_cast(glm::normalize(rotation));
  glm::vec3 t, r, s;
  Math::DecomposeTransform(local, t, r, s);
  tc.LocalPosition = t;
  tc.LocalRotation = r;
}

void SetWorldPosition(Entity e, const glm::vec3 &position) {
  glm::vec3 p;
  glm::quat q;
  WorldPose(e, p, q);
  SetWorldPose(e, position, q);
}

void Circle(Scene &scene, const glm::vec3 &center, const glm::vec3 &normal, float radius, const glm::vec4 &color, int segments) {
  const glm::vec3 a = std::fabs(normal.y) < 0.9f ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0);
  const glm::vec3 u = glm::normalize(glm::cross(normal, a)), v = glm::cross(normal, u);
  glm::vec3 previous(0.0f);
  for (int i = 0; i <= segments; ++i) {
    const float t = (float)i / (float)segments * glm::two_pi<float>();
    const glm::vec3 p = center + u * std::cos(t) * radius + v * std::sin(t) * radius;
    if (i > 0)
      scene.AddScriptLine(previous, p, color);
    previous = p;
  }
}

// A client playing online, and this a networked object: the server lends it to whoever holds it.
bool Networked(Entity e) { return Network::IsClient() && e.HasComponent<NetworkObjectComponent>(); }
bool IsOwner(UUID id) { return Network::GetOwner(id) == Network::GetLocalClientID(); }

// ---- XR Grabbable ----

// A physical grabbable's body as a type (rebuilt, moving as given) while it's held or pinned.
void SetHeldBodyType(Entity e, Rigidbody3DComponent::BodyType type, const glm::vec3 &velocity = glm::vec3(0.0f)) {
  auto &rb = e.GetComponent<Rigidbody3DComponent>();
  if (rb.Type == type)
    return;
  rb.Type = type;
  Physics::Get().RebuildMoving(e, velocity, glm::vec3(0.0f));
}

void ReleaseGrab(Entity e, XRGrabbableComponent &g) {
  HandState &hand = Get().Hands[g.HeldBy];
  hand.Holding = 0;
  if (g.SecondHand >= 0 && Get().Hands[g.SecondHand].Holding == e.GetUUID())
    Get().Hands[g.SecondHand].Holding = 0;
  g.SecondHand = -1;
  g.Anchor[0] = g.Anchor[1] = 0;
  g.Along[0] = g.Along[1] = 0.0f;
  g.Tracking = false;
  g.Untouched = 1.0f;
  if (g.HeldBodyType >= 0 && e.HasComponent<Rigidbody3DComponent>()) {
    // (back to the body it was: thrown if it moves on its own, else where it's put next)
    const auto type = (Rigidbody3DComponent::BodyType)g.HeldBodyType;
    SetHeldBodyType(e, type, type == Rigidbody3DComponent::BodyType::Dynamic ? hand.Velocity * g.ThrowMultiplier : glm::vec3(0.0f));
  } else if (e.HasComponent<Rigidbody3DComponent>()) {
    Physics::Get().SetVelocity(e, hand.Velocity * g.ThrowMultiplier, glm::vec3(0.0f));
  }
  g.HeldBodyType = -1;
  g.Pinned = false;
  g.HeldBy = -1;
  if (g.Taken) {
    g.Taken = false;
    Network::ReleaseOwnership(e.GetUUID()); // (the server carries on from here, as it's moving)
  }
}

// A physical one, pushed after the hand: moving at what closes the gap by the next physics step,
// so it's stopped by (and bounces off) what's in the way; put back in the hand past its break
// distance.
// How firmly a hand holds by a grip (a physical hold's pull toward the hand), and what being
// caught past the break distance does: Strong puts it back in the hand; the others lose it (a
// Weak grip at half the distance). False: it slipped out of the hand.
float Firmness(XRGripStrength s) { return s == XRGripStrength::Strong ? 1.0f : s == XRGripStrength::Moderate ? 0.6f : 0.3f; }

bool FollowPhysically(Scene &scene, Entity e, XRGrabbableComponent &g, const glm::vec3 &target, const glm::quat &targetRotation,
                      float dt, XRGripStrength grip) {
  glm::vec3 p;
  glm::quat q;
  WorldPose(e, p, q);
  const float strain = glm::distance(p, target);
  if (grip != XRGripStrength::Strong && strain > g.BreakDistance * (grip == XRGripStrength::Weak ? 0.5f : 1.0f))
    return false;
  if (strain > g.BreakDistance) {
    SetWorldPose(e, target, targetRotation);
    Physics::Get().SetVelocity(e, glm::vec3(0.0f), glm::vec3(0.0f));
    return true;
  }
  // Touching nothing: exactly where the hand has it, as if it were part of the hand (following
  // by velocity alone, it showed where the last physics step left it: a frame or more behind,
  // and a whole step behind while walking or turning). Moving with the hand's velocity, the next
  // step still finds what it runs into; then, touching that, it follows physically below and is
  // stopped or pushed by it.
  const glm::quat lastRotation(g.LastTargetRotation.w, g.LastTargetRotation.x, g.LastTargetRotation.y, g.LastTargetRotation.z);
  const bool tracked = g.Tracking && dt > 1e-5f;
  glm::vec3 handLinear(0.0f), handAngular(0.0f);
  if (tracked) {
    handLinear = (target - g.LastTarget) / dt;
    glm::quat turned = glm::normalize(targetRotation * glm::inverse(lastRotation));
    if (turned.w < 0.0f)
      turned = -turned;
    const glm::vec3 axis(turned.x, turned.y, turned.z);
    if (glm::length(axis) > 1e-6f)
      handAngular = glm::normalize(axis) * (2.0f * std::acos(std::clamp(turned.w, -1.0f, 1.0f)) / dt);
  }
  g.LastTarget = target;
  g.LastTargetRotation = {targetRotation.x, targetRotation.y, targetRotation.z, targetRotation.w};
  g.Tracking = true;
  // Touching nothing for a moment (and back close to the hand): exact again. Until then (a
  // contact that comes and goes as it scrapes along something) it stays physical, so it doesn't
  // flick between where the hand has it and where the physics left it.
  g.Untouched = Physics::Get().IsTouching(e) ? 0.0f : g.Untouched + dt;
  if (g.Untouched >= 0.12f && strain < 0.05f) {
    SetWorldPose(e, target, targetRotation);
    const float speed = glm::length(handLinear);
    Physics::Get().SetVelocity(e, speed > 30.0f ? handLinear * (30.0f / speed) : handLinear,
                               glm::length(handAngular) > 60.0f ? glm::normalize(handAngular) * 60.0f : handAngular);
    return true;
  }
  const float firm = Firmness(grip);
  const float step = std::max(dt, scene.GetFixedTimeStep());
  glm::vec3 linear = (target - p) / step * firm;
  if (const float speed = glm::length(linear); speed > 30.0f)
    linear *= 30.0f / speed;
  glm::quat turn = glm::normalize(targetRotation * glm::inverse(q));
  if (turn.w < 0.0f)
    turn = -turn;
  const float angle = 2.0f * std::acos(std::clamp(turn.w, -1.0f, 1.0f));
  const glm::vec3 axis(turn.x, turn.y, turn.z);
  glm::vec3 angular(0.0f);
  if (glm::length(axis) > 1e-6f)
    angular = glm::normalize(axis) * std::min(angle / step * firm, 60.0f);
  Physics::Get().SetVelocity(e, linear, angular);
  return true;
}

// ---- Grab anchors ----

// The anchors a grabbable is held by: on it and under it (not those of a grabbable further down).
void CollectAnchors(Entity e, Entity root, std::vector<Entity> &out) {
  if (e != root && e.HasComponent<XRGrabbableComponent>())
    return;
  if (e.HasComponent<XRGrabAnchorComponent>() && Active(e))
    out.push_back(e);
  for (UUID child : e.GetComponent<RelationshipComponent>().Children)
    if (Entity c = e.GetScene()->GetEntityByUUID(child))
      CollectAnchors(c, root, out);
}

// An anchor's pose in its grabbable's space (`along` metres along its handle).
void AnchorInObject(Entity object, Entity anchor, float along, glm::vec3 &position, glm::quat &rotation) {
  glm::vec3 op, ap;
  glm::quat oq, aq;
  WorldPose(object, op, oq);
  WorldPose(anchor, ap, aq);
  const glm::quat inverse = glm::inverse(oq);
  rotation = glm::normalize(inverse * aq);
  position = inverse * (ap + aq * glm::vec3(0.0f, 0.0f, along) - op);
}

// The hold that puts an anchor (at `along`) on the hand's grip: the object's pose from the grip.
void SnapOffset(Entity object, Entity anchor, float along, glm::vec3 &offsetPosition, glm::quat &offsetRotation) {
  glm::vec3 p;
  glm::quat q;
  AnchorInObject(object, anchor, along, p, q);
  offsetRotation = glm::inverse(q);
  offsetPosition = -(offsetRotation * p);
}

// The turn taking unit vector `from` onto unit vector `to`.
glm::quat RotationBetween(const glm::vec3 &from, const glm::vec3 &to) {
  const float c = glm::dot(from, to);
  if (c < -0.9999f) {
    glm::vec3 axis = glm::cross(glm::vec3(1, 0, 0), from);
    if (glm::length(axis) < 1e-3f)
      axis = glm::cross(glm::vec3(0, 1, 0), from);
    return glm::angleAxis(glm::pi<float>(), glm::normalize(axis));
  }
  const glm::vec3 axis = glm::cross(from, to);
  return glm::normalize(glm::quat(1.0f + c, axis.x, axis.y, axis.z));
}

struct Reach {
  Entity Object, Anchor; // (no Anchor: by the object's centre, it has none)
  float Along = 0.0f;
  float Distance = 1e9f;
};

// Where hand `h` at `at` can take hold of a grabbable: its nearest anchor in reach (one free for
// this hand), or with none, its centre within the Grab Radius. `held`: the anchor the other hand
// has (a handle can take both hands, a hand's width apart: `heldAlong` is where it holds it).
constexpr float kHandWidth = 0.1f;
bool ReachFor(Entity e, const XRGrabbableComponent &g, int h, const glm::vec3 &at, UUID held, float heldAlong, Reach &out) {
  std::vector<Entity> anchors;
  CollectAnchors(e, e, anchors);
  if (anchors.empty()) {
    glm::vec3 p;
    glm::quat q;
    WorldPose(e, p, q);
    const float d = glm::distance(at, p);
    if (d > g.GrabRadius)
      return false;
    out = Reach{e, {}, 0.0f, d};
    return true;
  }
  bool found = false;
  for (Entity a : anchors) {
    const auto &anchor = a.GetComponent<XRGrabAnchorComponent>();
    if (anchor.Hand >= 0 && anchor.Hand != h)
      continue;
    if (a.GetUUID() == held && anchor.Length < kHandWidth * 2.0f)
      continue;
    glm::vec3 p;
    glm::quat q;
    WorldPose(a, p, q);
    float along = 0.0f;
    if (anchor.Length > 0.0f) {
      const glm::vec3 axis = q * glm::vec3(0, 0, 1);
      along = std::clamp(glm::dot(at - p, axis), -anchor.Length * 0.5f, anchor.Length * 0.5f);
      if (a.GetUUID() == held && std::abs(along - heldAlong) < kHandWidth) // (beside the other hand)
        along = std::clamp(heldAlong + (along < heldAlong ? -kHandWidth : kHandWidth), -anchor.Length * 0.5f, anchor.Length * 0.5f);
      if (a.GetUUID() == held && std::abs(along - heldAlong) < kHandWidth * 0.99f)
        continue; // (no room on it beside the other hand)
      p += axis * along;
    }
    const float d = glm::distance(at, p);
    if (d <= anchor.Radius && d < out.Distance) {
      out = Reach{e, a, along, d};
      found = true;
    }
  }
  return found;
}

XRGripStrength StrengthOf(Scene &scene, UUID anchor) {
  if (!anchor)
    return XRGripStrength::Strong; // (held by its centre: as it's made to be)
  Entity a = scene.GetEntityByUUID(anchor);
  return a && a.HasComponent<XRGrabAnchorComponent>() ? a.GetComponent<XRGrabAnchorComponent>().Strength : XRGripStrength::Weak;
}
}

XRGripStrength XR::GetGripStrength(const Entity &grabbable) {
  if (!grabbable || !grabbable.HasComponent<XRGrabbableComponent>())
    return XRGripStrength::Strong;
  Entity e = grabbable;
  Scene &scene = *e.GetScene();
  const auto &g = e.GetComponent<XRGrabbableComponent>();
  if (g.HeldBy < 0)
    return XRGripStrength::Strong;
  XRGripStrength s = StrengthOf(scene, g.Anchor[g.HeldBy]);
  if (g.SecondHand >= 0) {
    // Two hands: the firmer of the two holds, and a Moderate grip is enough with both on it.
    s = std::min(s, StrengthOf(scene, g.Anchor[g.SecondHand]));
    if (s == XRGripStrength::Moderate)
      s = XRGripStrength::Strong;
  }
  return s;
}

namespace {

// Takes hold with hand `h` of what it reached: one free in its hand, or as the second hand on one
// the other hand holds by an anchor.
void TakeHold(Entity e, XRGrabbableComponent &g, int h, const Reach &r, const XRPose &grip) {
  HandState &hand = Get().Hands[h];
  hand.Holding = e.GetUUID();
  g.Anchor[h] = r.Anchor ? (uint64_t)r.Anchor.GetUUID() : 0;
  g.Along[h] = r.Along;
  if (g.Haptics)
    XR::Vibrate((XRHand)h, 0.5f, 0.05f);
  if (g.HeldBy >= 0) { // (the second hand)
    g.SecondHand = h;
    return;
  }
  g.HeldBy = h;
  // (taken from the server for as long as it's held; one of our own stays ours)
  if (Networked(e) && !(Network::IsClient() && Network::GetOwner(e.GetUUID()) == Network::GetLocalClientID()))
    g.Taken = Network::RequestOwnership(e.GetUUID());
  glm::vec3 me;
  glm::quat myRotation;
  WorldPose(e, me, myRotation);
  glm::quat offset(1, 0, 0, 0);
  g.OffsetPosition = glm::vec3(0.0f);
  if (r.Anchor)
    SnapOffset(e, r.Anchor, r.Along, g.OffsetPosition, offset);
  else if (g.KeepOffset) {
    offset = glm::inverse(grip.Rotation) * myRotation;
    g.OffsetPosition = glm::inverse(grip.Rotation) * (me - grip.Position);
  }
  g.OffsetRotation = {offset.x, offset.y, offset.z, offset.w};
  g.Pinned = false;
  if (g.Physical && e.HasComponent<Rigidbody3DComponent>()) {
    g.HeldBodyType = (int32_t)e.GetComponent<Rigidbody3DComponent>().Type;
    SetHeldBodyType(e, Rigidbody3DComponent::BodyType::Dynamic);
  }
}

} // namespace

bool XR::Grab(const Entity &grabbable, XRHand which, UUID anchor) {
  const int h = which == XRHand::Right ? 1 : 0;
  Entity e = grabbable;
  if (!IsActive() || !Active(e) || !e.HasComponent<XRGrabbableComponent>() || Get().Hands[h].Holding)
    return false;
  auto &g = e.GetComponent<XRGrabbableComponent>();
  if (g.HeldBy >= 0)
    return false;
  if (Networked(e) && Network::GetOwner(e.GetUUID()) != Network::kServer && !IsOwner(e.GetUUID()))
    return false; // (someone else's)
  const XRPose grip = ToWorld(Get().Hands[h].Grip);
  if (!grip.Valid)
    return false;
  Reach r;
  r.Object = e;
  std::vector<Entity> anchors;
  CollectAnchors(e, e, anchors);
  for (Entity a : anchors) {
    const auto &c = a.GetComponent<XRGrabAnchorComponent>();
    if (anchor ? a.GetUUID() != anchor : (c.Hand >= 0 && c.Hand != h))
      continue;
    if (!r.Anchor || c.Strength < r.Anchor.GetComponent<XRGrabAnchorComponent>().Strength)
      r.Anchor = a;
  }
  if (anchor && !r.Anchor)
    return false; // (not one of its anchors)
  if (!anchor && !r.Anchor && !anchors.empty())
    return false; // (none this hand may use)
  TakeHold(e, g, h, r, grip);
  return true;
}

namespace {

// The second hand lets go: the first keeps it.
void LetGoSecond(XRGrabbableComponent &g) {
  Get().Hands[g.SecondHand].Holding = 0;
  g.Anchor[g.SecondHand] = 0;
  g.Along[g.SecondHand] = 0.0f;
  g.SecondHand = -1;
}

// The first hand lets go of one held in both: the second hand carries on with it, as the first.
void HandOver(Scene &scene, Entity e, XRGrabbableComponent &g) {
  const int first = g.HeldBy, second = g.SecondHand;
  Get().Hands[first].Holding = 0;
  g.Anchor[first] = 0;
  g.Along[first] = 0.0f;
  g.HeldBy = second;
  g.SecondHand = -1;
  glm::quat offset(1, 0, 0, 0);
  g.OffsetPosition = glm::vec3(0.0f);
  if (Entity a = scene.GetEntityByUUID(g.Anchor[second]))
    SnapOffset(e, a, g.Along[second], g.OffsetPosition, offset);
  g.OffsetRotation = {offset.x, offset.y, offset.z, offset.w};
}

void UpdateGrabbables(Scene &scene, float dt) {
  std::vector<Entity> all;
  for (auto id : scene.GetAllComponentsWith<XRGrabbableComponent>())
    if (Entity e{id, &scene}; Active(e))
      all.push_back(e);
  if (!XR::IsActive()) {
    for (Entity e : all)
      if (auto &g = e.GetComponent<XRGrabbableComponent>(); g.HeldBy >= 0)
        ReleaseGrab(e, g);
    return;
  }

  // A free hand squeezing takes hold of the nearest thing in reach: an anchor of something, a
  // free one's centre (with no anchors), or a second anchor of what the other hand holds.
  for (int h = 0; h < 2; ++h) {
    HandState &hand = Get().Hands[h];
    if (hand.Holding || !XR::WasPressed((XRHand)h, XRButton::Grip))
      continue;
    const XRPose grip = XR::ToWorld(hand.Grip);
    if (!grip.Valid)
      continue;
    Reach best;
    for (Entity e : all) {
      const auto &g = e.GetComponent<XRGrabbableComponent>();
      const bool ours = g.HeldBy >= 0;
      if (ours && (g.SecondHand >= 0 || !g.Anchor[g.HeldBy]))
        continue; // (two hands on it already; or held by its centre: one hand's)
      // (Someone else has it.)
      if (!ours && Networked(e) && Network::GetOwner(e.GetUUID()) != Network::kServer && !IsOwner(e.GetUUID()))
        continue;
      Reach r;
      r.Distance = best.Distance;
      if (ReachFor(e, g, h, grip.Position, ours ? (UUID)g.Anchor[g.HeldBy] : UUID(0), ours ? g.Along[g.HeldBy] : 0.0f, r) &&
          (!ours || r.Anchor))
        best = r;
    }
    if (best.Object)
      TakeHold(best.Object, best.Object.GetComponent<XRGrabbableComponent>(), h, best, grip);
  }

  for (Entity e : all) {
    auto &g = e.GetComponent<XRGrabbableComponent>();
    if (g.HeldBy < 0)
      continue;
    HandState &hand = Get().Hands[g.HeldBy];
    if (g.Taken && !Network::IsClient())
      g.Taken = false; // (the connection went: nothing to give back)
    if (g.SecondHand >= 0 && (!XR::IsButtonDown((XRHand)g.SecondHand, XRButton::Grip) ||
                              Get().Hands[g.SecondHand].Holding != e.GetUUID()))
      LetGoSecond(g);
    if (!XR::IsButtonDown((XRHand)g.HeldBy, XRButton::Grip) || hand.Holding != e.GetUUID()) {
      if (g.SecondHand >= 0 && hand.Holding == e.GetUUID())
        HandOver(scene, e, g);
      else
        ReleaseGrab(e, g);
      continue;
    }
    if (g.Taken && !Network::HasAuthority(e.GetUUID())) {
      // The server gave it to someone else first: let go of it.
      g.Taken = false;
      if (g.SecondHand >= 0)
        LetGoSecond(g);
      hand.Holding = 0;
      g.Anchor[g.HeldBy] = 0;
      g.HeldBy = -1;
      if (g.HeldBodyType >= 0 && e.HasComponent<Rigidbody3DComponent>())
        SetHeldBodyType(e, (Rigidbody3DComponent::BodyType)g.HeldBodyType);
      g.HeldBodyType = -1;
      g.Pinned = false;
      continue;
    }
    // Held: where the hand puts it (pushed there, if it's physical), unless a script has pinned it.
    const bool physical = g.HeldBodyType >= 0 && e.HasComponent<Rigidbody3DComponent>();
    if (physical)
      SetHeldBodyType(e, g.Pinned ? Rigidbody3DComponent::BodyType::Kinematic : Rigidbody3DComponent::BodyType::Dynamic);
    if (g.Pinned)
      continue;
    const XRPose grip = XR::ToWorld(hand.Grip);
    if (!grip.Valid)
      continue;
    const glm::quat offset(g.OffsetRotation.w, g.OffsetRotation.x, g.OffsetRotation.y, g.OffsetRotation.z);
    glm::vec3 target = grip.Position + grip.Rotation * g.OffsetPosition;
    glm::quat targetRotation = grip.Rotation * offset;
    // Two hands: turned so the second hand's anchor comes to that hand, about the first's.
    if (g.SecondHand >= 0) {
      const XRPose other = XR::ToWorld(Get().Hands[g.SecondHand].Grip);
      Entity firstAnchor = scene.GetEntityByUUID(g.Anchor[g.HeldBy]), secondAnchor = scene.GetEntityByUUID(g.Anchor[g.SecondHand]);
      if (other.Valid && firstAnchor && secondAnchor) {
        glm::vec3 a, b;
        glm::quat qa, qb;
        AnchorInObject(e, firstAnchor, g.Along[g.HeldBy], a, qa);
        AnchorInObject(e, secondAnchor, g.Along[g.SecondHand], b, qb);
        const glm::vec3 from = targetRotation * (b - a), to = other.Position - grip.Position;
        if (glm::length(from) > 1e-3f && glm::length(to) > 1e-3f) {
          targetRotation = glm::normalize(RotationBetween(glm::normalize(from), glm::normalize(to)) * targetRotation);
          target = grip.Position - targetRotation * a;
        }
      }
    }
    if (physical) {
      if (!FollowPhysically(scene, e, g, target, targetRotation, dt, XR::GetGripStrength(e))) {
        // Caught, and the grip wasn't enough: knocked out of the hand.
        if (g.Haptics)
          XR::Vibrate((XRHand)g.HeldBy, 0.9f, 0.12f);
        ReleaseGrab(e, g);
      }
      continue;
    }
    SetWorldPose(e, target, targetRotation);
    if (e.HasComponent<Rigidbody3DComponent>())
      Physics::Get().SetVelocity(e, glm::vec3(0.0f), glm::vec3(0.0f)); // (the hand moves it, not gravity)
  }
  // A hand holding something that's gone lets go.
  for (HandState &hand : Get().Hands)
    if (hand.Holding && !scene.GetEntityByUUID(hand.Holding))
      hand.Holding = 0;
}

// ---- XR Locomotion ----

void TurnAroundHead(Entity rig, float degrees) {
  glm::vec3 rigPos;
  glm::quat rigRot;
  WorldPose(rig, rigPos, rigRot);
  const glm::vec3 head = XR::ToWorld(XR::GetHeadPose()).Position;
  const glm::quat turn = glm::angleAxis(glm::radians(degrees), glm::vec3(0, 1, 0));
  SetWorldPose(rig, head + turn * (rigPos - head), turn * rigRot); // (the head stays where it is)
}

// What the rig's own ground and wall checks leave out: the rig, what its hands hold, and the
// avatars it drives.
PhysicsQueries::Options OwnBodyLeftOut(Scene &scene, Entity rig) {
  PhysicsQueries::Options o;
  o.Ignore = rig.GetUUID();
  for (const HandState &hand : Get().Hands)
    if (hand.Holding)
      o.IgnoreAlso.push_back(hand.Holding);
  for (auto id : scene.GetReg().view<XRAvatarComponent>()) {
    Entity a{id, &scene};
    if (a.GetComponent<XRAvatarComponent>().Driving)
      o.IgnoreAlso.push_back(a.GetUUID());
  }
  return o;
}

// The move, less what would go into a wall (it slides along it): checked at knee and chest
// height from under the head.
glm::vec3 BlockedByWalls(Scene &scene, Entity rig, const XRLocomotionComponent &l, const glm::vec3 &rigPos, const glm::vec3 &headPos,
                         glm::vec3 step, float minNormalY) {
  const float length = glm::length(step);
  if (length < 1e-6f)
    return step;
  const PhysicsQueries::Options options = OwnBodyLeftOut(scene, rig);
  constexpr float kBodyRadius = 0.2f;
  for (float height : {l.StepHeight + 0.15f, 1.1f}) {
    const glm::vec3 from(headPos.x, rigPos.y + height, headPos.z);
    const glm::vec3 dir = step / glm::length(step);
    PhysicsQueries::Hit hit;
    if (!PhysicsQueries::SphereCast(scene, from, from + dir * (glm::length(step) + 0.05f), kBodyRadius, options, hit))
      continue;
    if (hit.Normal.y >= minNormalY)
      continue; // (ground: something to walk up)
    glm::vec3 n(hit.Normal.x, 0.0f, hit.Normal.z);
    if (glm::length(n) < 1e-4f)
      continue;
    n = glm::normalize(n);
    const float into = glm::dot(step, n);
    if (into < 0.0f)
      step -= n * into; // (slide along it)
  }
  return step;
}

// Keeps the rig's floor on the ground under the head: up slopes and steps, down (falling) off
// edges.
void FollowGround(Scene &scene, Entity rig, XRLocomotionComponent &l, const glm::vec3 &headPos, float minNormalY, float dt) {
  glm::vec3 p;
  glm::quat q;
  WorldPose(rig, p, q);
  const PhysicsQueries::Options options = OwnBodyLeftOut(scene, rig);
  const float top = p.y + std::max(l.StepHeight, 0.0f) + 0.3f;
  PhysicsQueries::Hit hit;
  const glm::vec3 from(headPos.x, top, headPos.z), to(headPos.x, p.y - 60.0f, headPos.z);
  if (!PhysicsQueries::SphereCast(scene, from, to, 0.05f, options, hit)) {
    // Nothing under the feet: perhaps they're under the ground (moved there by a script, or up a
    // slope faster than a step at a time). The ground between the head and the feet lifts them.
    const glm::vec3 eyes(headPos.x, std::max(headPos.y, top), headPos.z);
    if (eyes.y > top && PhysicsQueries::SphereCast(scene, eyes, from, 0.05f, options, hit) &&
        hit.Normal.y >= minNormalY * 0.9f)
      SetWorldPose(rig, glm::vec3(p.x, hit.Point.y, p.z), q);
    l.FallSpeed = 0.0f; // (nothing at all under: stays put rather than falling forever)
    return;
  }
  const float ground = hit.Point.y;
  if (ground >= p.y - 0.01f) {
    l.FallSpeed = 0.0f;
    if (ground > p.y + 1e-4f && hit.Normal.y >= minNormalY * 0.9f)
      SetWorldPose(rig, glm::vec3(p.x, ground, p.z), q);
    return;
  }
  // Over a drop: down a step at once, further by falling.
  if (p.y - ground <= l.StepHeight && l.FallSpeed == 0.0f) {
    SetWorldPose(rig, glm::vec3(p.x, ground, p.z), q);
    return;
  }
  l.FallSpeed = std::min(l.FallSpeed + 9.81f * dt, 50.0f);
  SetWorldPose(rig, glm::vec3(p.x, std::max(ground, p.y - l.FallSpeed * dt), p.z), q);
  if (p.y - l.FallSpeed * dt <= ground)
    l.FallSpeed = 0.0f;
}

void UpdateLocomotion(Scene &scene, Entity e, XRLocomotionComponent &l, float dt) {
  const XRHand moveHand = l.MoveHand == 1 ? XRHand::Right : XRHand::Left;
  const XRHand turnHand = moveHand == XRHand::Left ? XRHand::Right : XRHand::Left;
  const XRPose head = XR::ToWorld(XR::GetHeadPose());

  // Walking: the way the head faces; with FollowGround, over the ground and not through walls.
  const glm::vec2 move = XR::GetThumbstick(moveHand);
  const float minNormalY = std::cos(glm::radians(l.MaxGroundSlope));
  if (l.Walk && head.Valid && glm::length(move) > 0.15f) {
    glm::vec3 forward = head.Rotation * glm::vec3(0, 0, -1);
    forward.y = 0.0f;
    if (glm::length(forward) > 1e-4f) {
      forward = glm::normalize(forward);
      const glm::vec3 right = glm::cross(forward, glm::vec3(0, 1, 0));
      glm::vec3 p;
      glm::quat q;
      WorldPose(e, p, q);
      glm::vec3 step = (forward * move.y + right * move.x) * l.MoveSpeed * dt;
      if (l.FollowGround)
        step = BlockedByWalls(scene, e, l, p, head.Position, step, minNormalY);
      SetWorldPose(e, p + step, q);
    }
  }
  if (l.FollowGround && head.Valid && !l.Aiming)
    FollowGround(scene, e, l, head.Position, minNormalY, dt);

  const glm::vec2 turn = XR::GetThumbstick(turnHand);
  HandState &aimingHand = Get().Hands[(size_t)turnHand];

  // Teleport: forward on the stick aims, letting go jumps.
  if (l.Teleport && !l.Aiming && turn.y > 0.7f && !aimingHand.Holding)
    l.Aiming = true;
  if (l.Aiming) {
    aimingHand.Teleporting = true;
    const XRPose aim = XR::ToWorld(XR::GetAimPose(turnHand));
    l.TargetValid = false;
    if (aim.Valid) {
      glm::vec3 p = aim.Position;
      glm::vec3 v = aim.Rotation * glm::vec3(0, 0, -1) * l.TeleportReach;
      std::vector<glm::vec3> arc{p};
      for (int i = 0; i < 90; ++i) {
        const float step = 0.03f;
        const glm::vec3 next = p + v * step;
        v.y -= 9.81f * step;
        UUID hitEntity = 0;
        glm::vec3 point, normal;
        if (Physics::Get().RayCast(CatPhysics::Dimension::Three, p, next, hitEntity, point, normal)) {
          arc.push_back(point);
          l.Target = point;
          l.TargetValid = normal.y >= minNormalY;
          break;
        }
        arc.push_back(next);
        p = next;
      }
      const glm::vec4 color = l.TargetValid ? glm::vec4(0.3f, 1.0f, 0.5f, 1.0f) : glm::vec4(1.0f, 0.35f, 0.3f, 1.0f);
      for (size_t i = 1; i < arc.size(); ++i)
        scene.AddScriptLine(arc[i - 1], arc[i], color);
      if (l.TargetValid) {
        Circle(scene, l.Target + glm::vec3(0, 0.01f, 0), {0, 1, 0}, 0.3f, color, 32);
        Circle(scene, l.Target + glm::vec3(0, 0.01f, 0), {0, 1, 0}, 0.05f, color, 12);
      }
    }
    if (turn.y < 0.3f) { // let go: there (the head over the spot, the floor on the ground)
      if (l.TargetValid && head.Valid) {
        glm::vec3 rig;
        glm::quat q;
        WorldPose(e, rig, q);
        SetWorldPosition(e, glm::vec3(rig.x + l.Target.x - head.Position.x, l.Target.y, rig.z + l.Target.z - head.Position.z));
        XR::Vibrate(turnHand, 0.3f, 0.05f);
      }
      l.Aiming = false;
      aimingHand.Teleporting = false;
    }
    return; // (no turning while aiming)
  }

  // Turning.
  if (l.TurnMode == XRTurnMode::Snap) {
    if (l.SnapReady && std::fabs(turn.x) > 0.7f) {
      TurnAroundHead(e, turn.x > 0.0f ? -l.SnapAngle : l.SnapAngle);
      l.SnapReady = false;
    } else if (std::fabs(turn.x) < 0.3f) {
      l.SnapReady = true;
    }
  } else if (l.TurnMode == XRTurnMode::Smooth && std::fabs(turn.x) > 0.15f) {
    TurnAroundHead(e, -turn.x * l.TurnSpeed * dt);
  }
}

// ---- XR UI Pointer ----

constexpr float kBehind = 0.06f; // (the touch ray starts this far back along the finger)

// Where a hand's fingertip is and which way the finger points: the index finger with tracked
// hands, the front of the controller with controllers.
bool Fingertip(XRHand hand, glm::vec3 &tip, glm::vec3 &direction) {
  if (XR::IsHandTracked(hand)) {
    const XRPose end = XR::ToWorld(XR::GetJoint(hand, XRHandJoint::IndexTip));
    const XRPose before = XR::ToWorld(XR::GetJoint(hand, XRHandJoint::IndexIntermediate));
    if (!end.Valid || !before.Valid)
      return false;
    tip = end.Position;
    const glm::vec3 along = tip - before.Position;
    if (glm::length(along) < 1e-4f)
      return false;
    direction = glm::normalize(along);
    return true;
  }
  const XRPose aim = XR::ToWorld(XR::GetAimPose(hand));
  if (!aim.Valid)
    return false;
  direction = aim.Rotation * glm::vec3(0.0f, 0.0f, -1.0f);
  tip = aim.Position + direction * 0.04f;
  return true;
}

// A fingertip at a panel takes the pointer: its ray runs along the finger from just behind the
// tip, pressing while the tip is at the surface. True when one has it this frame.
bool UpdateTouch(Scene &scene, XRUIPointerComponent &p) {
  if (!p.Touch) {
    p.Touching = -1;
    return false;
  }
  EventSystem &events = EventSystem::Get();
  if (events.GetContext() != &scene)
    return false; // (its UI isn't this scene's yet: the first frame of play)
  struct Candidate {
    bool Hit = false;
    float Depth = 0.0f; // the fingertip's distance in front of the surface (past it: < 0)
    glm::vec3 Tip{0.0f}, Dir{0.0f};
    UUID Entity = 0;
  } hands[2];
  for (int h = 0; h < 2; ++h) {
    const HandState &state = Get().Hands[h];
    glm::vec3 tip, dir;
    if (state.Holding || state.Teleporting || !Fingertip((XRHand)h, tip, dir))
      continue;
    // (a pressing fingertip keeps pressing a little further out than it pressed from)
    const float reach = kBehind + std::max(p.TouchHover, p.TouchRelease);
    const EventSystem::RayHit hit = events.CastRay(tip - dir * kBehind, dir, reach);
    if (hit.Hit)
      hands[h] = {true, hit.Distance - kBehind, tip, dir, hit.Entity};
  }
  // The hand that has it keeps it while it's still at a panel; else the closest one.
  int best = p.Touching >= 0 && hands[p.Touching].Hit ? p.Touching : -1;
  if (best < 0)
    for (int h = 0; h < 2; ++h)
      if (hands[h].Hit && hands[h].Depth <= p.TouchHover && (best < 0 || hands[h].Depth < hands[best].Depth))
        best = h;
  if (best < 0) {
    if (p.Touching >= 0 && p.TouchDown && p.Haptics)
      XR::Vibrate((XRHand)p.Touching, 0.2f, 0.02f);
    p.Touching = -1;
    p.TouchDown = false;
    return false;
  }
  const Candidate &c = hands[best];
  if (best != p.Touching)
    p.TouchDown = false;
  p.Touching = best;
  const bool wasDown = p.TouchDown;
  p.TouchDown = wasDown ? c.Depth <= p.TouchRelease : c.Depth <= p.TouchPress;
  if (p.Haptics && p.TouchDown != wasDown)
    XR::Vibrate((XRHand)best, p.TouchDown ? 0.35f : 0.2f, 0.025f);
  events.SetRay(c.Tip - c.Dir * kBehind, c.Dir, p.TouchDown, kBehind + p.TouchHover + p.TouchRelease);
  if (p.ShowLaser) // (a dot where it touches)
    Circle(scene, events.CastRay(c.Tip - c.Dir * kBehind, c.Dir, 1.0f).Point, -c.Dir, 0.006f,
           p.TouchDown ? glm::vec4(0.3f, 1.0f, 0.5f, 1.0f) : glm::vec4(0.4f, 0.8f, 1.0f, 1.0f), 12);
  p.LastHit = c.Entity;
  return true;
}

void UpdateUIPointer(Scene &scene, XRUIPointerComponent &p) {
  if (UpdateTouch(scene, p))
    return;
  // Which hand points: the one asked for, or whichever pulled its trigger last.
  if (p.Hand == 0 || p.Hand == 1)
    p.PointingHand = p.Hand;
  else
    for (int h = 0; h < 2; ++h)
      if (XR::WasPressed((XRHand)h, XRButton::Trigger))
        p.PointingHand = h;
  const XRHand hand = (XRHand)std::clamp(p.PointingHand, 0, 1);
  const HandState &state = Get().Hands[(size_t)hand];
  if (state.Holding || state.Teleporting) // (that hand is busy)
    return;
  const XRPose aim = XR::ToWorld(XR::GetAimPose(hand));
  if (!aim.Valid)
    return;

  EventSystem &events = EventSystem::Get();
  if (events.GetContext() != &scene)
    return; // (its UI isn't this scene's yet: the first frame of play)
  const glm::vec3 origin = aim.Position;
  const glm::vec3 direction = aim.Rotation * glm::vec3(0.0f, 0.0f, -1.0f);
  const bool pressed = XR::IsButtonDown(hand, XRButton::Trigger);
  // Touch-only UI (XR::SetTouchOnly) isn't for lasers: the ray stops short of it.
  float reach = p.MaxDistance;
  const EventSystem::RayHit ahead = events.CastRay(origin, direction, p.MaxDistance);
  const bool blocked = ahead.Hit && XR::IsTouchOnly(ahead.Entity);
  if (blocked)
    reach = std::max(ahead.Distance - 0.001f, 0.0f);
  events.SetRay(origin, direction, pressed, reach);

  // The laser: to what it hits (last frame's UI update), or a short stub (up to touch-only UI).
  const EventSystem::RayHit hit = blocked ? EventSystem::RayHit{} : events.GetRayHit();
  if (p.ShowLaser) {
    const float length = hit.Hit ? hit.Distance : blocked ? std::min(p.IdleLength, ahead.Distance) : p.IdleLength;
    const glm::vec4 color = !hit.Hit ? glm::vec4(1.0f, 1.0f, 1.0f, 0.5f) : pressed ? glm::vec4(0.3f, 1.0f, 0.5f, 1.0f) : glm::vec4(0.4f, 0.8f, 1.0f, 1.0f);
    scene.AddScriptLine(origin, origin + direction * length, color);
    if (hit.Hit)
      Circle(scene, hit.Point, -direction, 0.008f + hit.Distance * 0.004f, color, 16);
  }
  if (p.Haptics) {
    if (hit.Hit && (uint64_t)hit.Entity != p.LastHit)
      XR::Vibrate(hand, 0.15f, 0.02f);
    if (hit.Hit && XR::WasPressed(hand, XRButton::Trigger))
      XR::Vibrate(hand, 0.4f, 0.04f);
  }
  p.LastHit = hit.Hit ? (uint64_t)hit.Entity : 0;
}

// ---- XR Avatar ----

Entity FindChildNamed(Entity root, const std::string &name) {
  for (UUID child : root.GetComponent<RelationshipComponent>().Children) {
    Entity c = root.GetScene()->GetEntityByUUID(child);
    if (!c)
      continue;
    if (c.GetName() == name)
      return c;
    if (Entity deeper = FindChildNamed(c, name))
      return deeper;
  }
  return {};
}

void SetRenderLayers(Entity e, uint32_t mask) {
  e.GetOrAddComponent<LayerComponent>().RenderLayers = mask;
  for (UUID child : e.GetComponent<RelationshipComponent>().Children)
    if (Entity c = e.GetScene()->GetEntityByUUID(child))
      SetRenderLayers(c, mask);
}

void SetRigHandsShown(Entity rig, bool shown) {
  for (const char *name : {"Left Hand", "Right Hand", "Left Hand Model", "Right Hand Model"})
    if (Entity o = FindChildNamed(rig, name))
      SetRenderLayers(o, shown ? 1u : 0u);
}

Entity RigHeadCamera(Entity rig) {
  Entity head = FindChildNamed(rig, "Head");
  return head && head.HasComponent<CameraComponent>() ? head : Entity{};
}

void StartDriving(Entity e, XRAvatarComponent &a, Entity rig) {
  a.Driving = true;
  CE_CLI_INFO("XR: avatar '{}' follows this headset", e.GetName());
  const int layer = std::clamp(a.OwnHeadRenderLayer, 1, 31);
  // Our head on its own layer, which the rig's camera (the eyes) leaves out.
  if (Entity head = FindChildNamed(e, e.HasComponent<AvatarComponent>() ? e.GetComponent<AvatarComponent>().BoneName(AvatarBone::Head) : "Head")) {
    a.HiddenMask = 1u << layer;
    SetRenderLayers(head, a.HiddenMask);
    if (Entity eyes = RigHeadCamera(rig))
      eyes.GetComponent<CameraComponent>().CullingMask &= ~a.HiddenMask;
  }
  if (a.HideRigHands)
    SetRigHandsShown(rig, false);
}

void StopDriving(Scene &scene, Entity e, XRAvatarComponent &a) {
  if (!a.Driving)
    return;
  a.Driving = false;
  Entity rig = XR::GetRig() ? scene.GetEntityByUUID(XR::GetRig()) : Entity{};
  if (rig && a.HiddenMask)
    if (Entity eyes = RigHeadCamera(rig))
      eyes.GetComponent<CameraComponent>().CullingMask |= a.HiddenMask;
  if (Entity head = FindChildNamed(e, e.HasComponent<AvatarComponent>() ? e.GetComponent<AvatarComponent>().BoneName(AvatarBone::Head) : "Head"))
    SetRenderLayers(head, 1u);
  a.HiddenMask = 0;
  if (rig && a.HideRigHands)
    SetRigHandsShown(rig, true);
}

void UpdateAvatar(Scene &scene, Entity e, XRAvatarComponent &a) {
  // Only the player's own copy follows the headset (offline: always; a server: never).
  const bool ours = Network::IsServer() ? false : Network::IsClient() ? IsOwner(e.GetUUID()) : true;
  Entity rig = XR::GetRig() ? scene.GetEntityByUUID(XR::GetRig()) : Entity{};
  if (!ours || !rig || !XR::IsActive() || !e.HasComponent<AvatarComponent>()) {
    StopDriving(scene, e, a);
    return;
  }
  const XRPose head = XR::ToWorld(XR::GetHeadPose());
  if (!head.Valid)
    return;
  if (!a.Driving)
    StartDriving(e, a, rig);

  // Standing on the rig's floor, under the head, turned as the rig is.
  const glm::vec3 eyes = head.Position;
  const glm::quat look = head.Rotation;
  glm::vec3 floor;
  glm::quat rigTurn;
  WorldPose(rig, floor, rigTurn);
  SetWorldPose(e, glm::vec3(eyes.x, floor.y, eyes.z), rigTurn);

  glm::vec3 positions[3];
  glm::quat rotations[3];
  positions[0] = eyes + look * a.HeadOffset;
  rotations[0] = look;
  for (int h = 0; h < 2; ++h) {
    const XRPose grip = XR::ToWorld(XR::GetHandPose((XRHand)h));
    if (grip.Valid) {
      a.LastPosition[h] = grip.Position;
      a.LastRotation[h] = {grip.Rotation.x, grip.Rotation.y, grip.Rotation.z, grip.Rotation.w};
      a.LastValid[h] = true;
    }
    const float side = h == 0 ? -1.0f : 1.0f;
    glm::quat q;
    if (a.LastValid[h]) {
      const glm::vec3 turn = glm::radians(glm::vec3(a.HandRotation.x, a.HandRotation.y * side, a.HandRotation.z * side));
      q = glm::quat(a.LastRotation[h].w, a.LastRotation[h].x, a.LastRotation[h].y, a.LastRotation[h].z) * glm::quat(turn);
      positions[1 + h] = a.LastPosition[h] + q * a.HandOffset;
    } else {
      // (Not tracked yet: hanging at the sides.)
      q = glm::angleAxis(glm::eulerAngles(look).y, glm::vec3(0, 1, 0));
      positions[1 + h] = glm::vec3(eyes.x, floor.y, eyes.z) + q * glm::vec3(side * 0.25f, 0.8f, 0.0f);
    }
    rotations[1 + h] = q;
  }
  const bool given[3] = {true, true, true};
  SetAvatarTracking(e, positions, rotations, given);
  auto &tracking = e.GetComponent<AvatarComponent>().Tracking;
  tracking.LeftGrip = std::clamp(XR::GetGrip(XRHand::Left), 0.0f, 1.0f);
  tracking.RightGrip = std::clamp(XR::GetGrip(XRHand::Right), 0.0f, 1.0f);
  // The thumb and index as the hand shows them (pointing, a thumbs-up), when it shows any.
  auto finger = [](XRHand hand, XRFinger f) { return XR::HasHandJoints(hand) ? std::clamp(XR::GetFingerCurl(hand, f), 0.0f, 1.0f) : -1.0f; };
  tracking.LeftThumb = finger(XRHand::Left, XRFinger::Thumb);
  tracking.LeftIndex = finger(XRHand::Left, XRFinger::Index);
  tracking.RightThumb = finger(XRHand::Right, XRFinger::Thumb);
  tracking.RightIndex = finger(XRHand::Right, XRFinger::Index);
}

// ---- XR Hand Model ----

// Each hand model's material: its colour, made while the game runs.
std::unordered_map<UUID, std::pair<glm::vec4, AssetHandle>> s_HandMaterials;

AssetHandle HandMaterial(UUID id, const glm::vec4 &color) {
  auto it = s_HandMaterials.find(id);
  if (it != s_HandMaterials.end() && it->second.first == color && AssetManager::GetRuntimeAsset(it->second.second))
    return it->second.second;
  if (it != s_HandMaterials.end())
    AssetManager::RemoveRuntimeAsset(it->second.second);
  Ref<Material> material = CreateRef<Material>();
  material->BaseColor = color;
  material->Roughness = 0.7f;
  const AssetHandle handle = AssetManager::AddRuntimeAsset(material);
  s_HandMaterials[id] = {color, handle};
  return handle;
}

glm::mat4 Piece(const glm::vec3 &position, const glm::quat &rotation, const glm::vec3 &scale) {
  return glm::translate(glm::mat4(1.0f), position) * glm::mat4_cast(rotation) * glm::scale(glm::mat4(1.0f), scale);
}

// The XR Avatar following this headset, posed (null: none).
Entity DrivenAvatar(Scene &scene, const AvatarRig *&rig) {
  for (auto id : scene.GetAllComponentsWith<XRAvatarComponent>()) {
    Entity e{id, &scene};
    if (!e.GetComponent<XRAvatarComponent>().Driving)
      continue;
    if ((rig = scene.GetAvatarRig(e.GetUUID())))
      return e;
  }
  return {};
}

// The avatar's hand turn from a grip's (as UpdateAvatar poses it).
glm::quat AvatarHandTurn(const XRAvatarComponent &a, int h, const glm::quat &grip) {
  const float side = h == 0 ? -1.0f : 1.0f;
  return grip * glm::quat(glm::radians(glm::vec3(a.HandRotation.x, a.HandRotation.y * side, a.HandRotation.z * side)));
}
} // namespace

namespace XRDetail {
bool OwnAvatarArm(Scene &scene, int hand, const glm::quat &gripRotation, glm::vec3 &shoulder, float &reach, glm::vec3 &wristFromGrip) {
  const AvatarRig *rig = nullptr;
  Entity e = DrivenAvatar(scene, rig);
  if (!e || !rig->Arm(e, hand == 0 ? -1 : 1, shoulder, reach))
    return false;
  // (posed last frame: carried to where the body stands now, should the rig have moved or turned
  // since, as the avatar is placed each frame: under the eyes, turned as the rig is)
  const XRPose head = ToWorld(Get().Head);
  Entity rigEntity = Get().Rig ? scene.GetEntityByUUID(Get().Rig) : Entity{};
  if (head.Valid && rigEntity) {
    const glm::mat4 last = e.GetWorldTransform();
    glm::vec3 floor;
    glm::quat rigTurn;
    WorldPose(rigEntity, floor, rigTurn);
    const glm::vec3 size(glm::length(glm::vec3(last[0])), glm::length(glm::vec3(last[1])), glm::length(glm::vec3(last[2])));
    const glm::mat4 now = glm::translate(glm::mat4(1.0f), glm::vec3(head.Position.x, floor.y, head.Position.z)) *
                          glm::mat4_cast(rigTurn) * glm::scale(glm::mat4(1.0f), size);
    shoulder = glm::vec3(now * glm::inverse(last) * glm::vec4(shoulder, 1.0f));
  }
  const auto &a = e.GetComponent<XRAvatarComponent>();
  wristFromGrip = AvatarHandTurn(a, hand, gripRotation) * a.HandOffset;
  return true;
}
} // namespace XRDetail

bool XR::MeasureAvatar(const Entity &target, float &scale, float &armScale, bool &arms) {
  arms = false;
  Entity avatar = target;
  if (!avatar || !avatar.HasComponent<XRAvatarComponent>() || !IsActive())
    return false;
  Scene &scene = *avatar.GetScene();
  const AvatarRig *rig = scene.GetAvatarRig(avatar.GetUUID());
  Entity rigEntity = Get().Rig ? scene.GetEntityByUUID(Get().Rig) : Entity{};
  const XRPose head = ToWorld(Get().Head);
  float headHeight, armReach, shoulders, shoulderHeight;
  if (!rig || !rigEntity || !head.Valid || !rig->Measures(headHeight, armReach, shoulders, shoulderHeight))
    return false;
  const auto &a = avatar.GetComponent<XRAvatarComponent>();
  glm::vec3 floor;
  glm::quat rigTurn;
  WorldPose(rigEntity, floor, rigTurn);
  const glm::vec3 up = rigTurn * glm::vec3(0, 1, 0);
  // Height: their eyes over the floor, against the avatar's (its head bone less the eyes' offset).
  const float eyes = glm::dot(head.Position - floor, up);
  const float madeEyes = headHeight - a.HeadOffset.y;
  if (eyes < 0.3f || madeEyes < 0.1f)
    return false;
  scale = std::clamp(eyes / madeEyes, 0.5f, 1.6f);
  armScale = 1.0f;
  // Arms: a T, hands level with the shoulders and wide apart; shoulder to shoulder is the
  // avatar's (scaled), each arm half of what's left of the span, less the hand (grip to wrist).
  const HandState &l = Get().Hands[0], &r = Get().Hands[1];
  if (!l.TrackedGrip.Valid || !r.TrackedGrip.Valid)
    return true;
  const XRPose lg = ToWorld(l.TrackedGrip), rg = ToWorld(r.TrackedGrip);
  auto level = [&](const glm::vec3 &p) { return std::abs(glm::dot(p - floor, up) - shoulderHeight * scale) < 0.3f * scale; };
  glm::vec3 across = rg.Position - lg.Position;
  across -= up * glm::dot(across, up);
  glm::vec3 forward = head.Rotation * glm::vec3(0, 0, -1);
  forward -= up * glm::dot(forward, up);
  const float span = glm::length(across);
  const bool sideways = glm::length(forward) > 1e-3f && span > 1e-3f && std::abs(glm::dot(across / span, glm::normalize(forward))) < 0.5f;
  if (!level(lg.Position) || !level(rg.Position) || !sideways || span < shoulders * scale + 0.6f * scale)
    return true;
  const float hand = glm::length(a.HandOffset);
  const float arm = 0.5f * (span - shoulders * scale) - hand;
  armScale = std::clamp(arm / std::max(armReach * scale, 1e-3f), 0.7f, 1.4f);
  arms = true;
  return true;
}

void XR::UpdateComponents(Scene &scene, float dt) {
  CE_PROFILE_FUNCTION();
  const bool active = IsActive() && Get().RigScene == &scene;
  if (active) {
    for (auto id : scene.GetAllComponentsWith<XRLocomotionComponent>())
      if (Entity e{id, &scene}; Active(e))
        UpdateLocomotion(scene, e, e.GetComponent<XRLocomotionComponent>(), dt);
  }
  UpdateGrabbables(scene, dt); // (they let go when XR stops)
  if (active) {
    for (auto id : scene.GetAllComponentsWith<XRUIPointerComponent>())
      if (Entity e{id, &scene}; Active(e))
        UpdateUIPointer(scene, e.GetComponent<XRUIPointerComponent>());
  }
  for (auto id : scene.GetAllComponentsWith<XRAvatarComponent>()) {
    Entity e{id, &scene};
    auto &a = e.GetComponent<XRAvatarComponent>();
    if (Active(e))
      UpdateAvatar(scene, e, a);
    else
      StopDriving(scene, e, a);
  }
}

void XR::GetHandModelPieces(Entity entity, std::vector<DrawPiece> &out) {
  if (!entity || !entity.HasComponent<XRHandModelComponent>() || !IsActive())
    return;
  const auto &model = entity.GetComponent<XRHandModelComponent>();
  int h = model.Hand;
  if (h < 0) {
    const std::string &name = entity.GetName();
    h = name.find("Right") != std::string::npos || name.find("right") != std::string::npos ? 1 : 0;
  }
  const HandState &hand = Get().Hands[std::clamp(h, 0, 1)];
  if (!hand.HasJoints)
    return;
  const AssetHandle material = HandMaterial(entity.GetUUID(), model.Color);
  const AssetHandle cube = MeshLibrary::GetPrimitiveHandle(MeshPrimitive::Cube);
  auto joint = [&](int j) { return ToWorld(hand.Joints[(size_t)j]); };
  // A block from one point to another (its length along them, overhanging each end by `overhang`
  // so bent joints stay closed), its top facing `back` (the back of the hand).
  auto block = [&](const glm::vec3 &from, const glm::vec3 &to, const glm::vec3 &back, float width, float height, float overhang) {
    const glm::vec3 along = to - from;
    const float length = glm::length(along);
    if (length < 1e-4f)
      return;
    glm::vec3 up = back - along * (glm::dot(back, along) / (length * length));
    if (glm::length(up) < 1e-4f)
      up = glm::abs(along.y / length) < 0.9f ? glm::vec3(0, 1, 0) : glm::vec3(1, 0, 0);
    out.push_back({Piece((from + to) * 0.5f, glm::quatLookAt(along / length, glm::normalize(up)), glm::vec3(width, height, length + overhang * 2.0f)),
                   cube, material});
  };

  // All blocks, square-cut: the palm fitted to this hand's joints, from the wrist to the knuckles
  // (the fingers' first joints) and as wide as the index and little knuckles are apart, so every
  // finger starts on its front edge whatever the hand's size; then each finger bone a block,
  // narrowing toward the tip, overlapping at the joints so a bent finger has no gaps.
  const glm::vec3 wrist = joint((int)XRHandJoint::Wrist).Position;
  const glm::vec3 index = joint((int)XRHandJoint::IndexProximal).Position;
  const glm::vec3 little = joint((int)XRHandJoint::LittleProximal).Position;
  // (fingers as wide as their knuckles are apart, so they sit side by side without gaps; never
  // thinner than the model's Thickness; the palm deeper than a finger)
  const float t = std::max(model.Thickness, glm::distance(index, little) / 3.0f * 0.95f);
  const float palmDepth = std::max(model.PalmThickness, t * 1.35f);
  const glm::vec3 knuckles = (index + little) * 0.5f;
  const glm::vec3 palmBack = joint((int)XRHandJoint::Palm).Rotation * glm::vec3(0, 1, 0);
  // (the palm's front edge just past the knuckles, under the fingers' first blocks)
  const glm::vec3 forward = glm::length(knuckles - wrist) > 1e-4f ? glm::normalize(knuckles - wrist) : glm::vec3(0, 0, -1);
  block(wrist, knuckles + forward * (t * 0.25f), palmBack, glm::distance(index, little) + t, palmDepth, 0.0f);
  for (int f = 0; f < 5; ++f) {
    // The thumb's bones start at its metacarpal (a block of its own, from the palm's side); the
    // fingers' at the knuckle (their metacarpals are the palm).
    const int first = f == 0 ? (int)XRHandJoint::ThumbMetacarpal : (int)XRHandJoint::IndexProximal + (f - 1) * 5;
    for (int b = 0; b < 3; ++b) {
      const XRPose from = joint(first + b), to = joint(first + b + 1);
      const float width = t * (f == 0 ? 1.15f - b * 0.1f : 1.0f - b * 0.08f);
      block(from.Position, to.Position, from.Rotation * glm::vec3(0, 1, 0), width, width * 0.9f, b == 2 ? width * 0.15f : width * 0.4f);
    }
  }
}

} // namespace CatEngine
