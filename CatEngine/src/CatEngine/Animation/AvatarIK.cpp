#include "cepch.h" // IWYU pragma: keep
#include "AvatarIK.h"

#include "CatEngine/Math/Math.h"
#include "CatEngine/Physics/Physics.h"
#include "CatEngine/Scene/Entity.h"
#include "CatEngine/Scene/Scene.h"

#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <cmath>
#include <deque>

namespace CatEngine {

namespace {
// A hand's finger curls (thumb, index, the rest) from its tracking: the thumb and index as given,
// or as the grip when not.
glm::vec3 Curls(float grip, float thumb, float index) { return {thumb < 0.0f ? grip : thumb, index < 0.0f ? grip : index, grip}; }
} // namespace

namespace {

constexpr glm::vec3 kUp{0, 1, 0};
// How far a shoulder comes forward (a part of its arm's length) for a hand reaching further than
// the arm alone: the shoulder blade sliding round, as a real one does.
constexpr float kShoulderReach = 0.15f;
constexpr glm::vec3 kForward{0, 0, -1};

const char *const kBoneNames[(size_t)AvatarBone::Count] = {
    "Hips",         "Chest",         "Head",         "LeftUpperArm",  "LeftLowerArm",
    "LeftHand",     "RightUpperArm", "RightLowerArm", "RightHand",    "LeftUpperLeg",
    "LeftLowerLeg", "LeftFoot",      "RightUpperLeg", "RightLowerLeg", "RightFoot"};

float WrapAngle(float a) {
  while (a > glm::pi<float>())
    a -= glm::two_pi<float>();
  while (a < -glm::pi<float>())
    a += glm::two_pi<float>();
  return a;
}

glm::quat Yaw(float angle) { return glm::angleAxis(angle, kUp); }

// The way something faces, turned about the vertical: 0 faces -Z.
float YawOf(const glm::vec3 &forward) { return std::atan2(-forward.x, -forward.z); }

// A head's (or anything's) turn about the vertical, still sensible looking straight down or up.
float YawOf(const glm::quat &q) {
  glm::vec3 f = q * kForward;
  glm::vec3 flat{f.x, 0.0f, f.z};
  if (glm::length(flat) < 0.3f) {
    const glm::vec3 top = q * kUp * (f.y < 0.0f ? 1.0f : -1.0f); // (looking down, the top of the head faces forward)
    flat = glm::vec3(top.x, 0.0f, top.z) + flat;
  }
  return glm::length(flat) > 1e-5f ? YawOf(flat) : 0.0f;
}

glm::vec3 Mirror(const glm::vec3 &v, int side) { return {v.x * (float)side, v.y, v.z}; }

glm::vec3 AnyPerpendicular(const glm::vec3 &v) {
  const glm::vec3 other = std::abs(v.y) < 0.9f ? kUp : glm::vec3(1, 0, 0);
  return glm::normalize(glm::cross(v, other));
}

// The rotation taking one direction to another, a second (reference) direction deciding the turn
// about it.
glm::quat FrameRotation(const glm::vec3 &fromDir, const glm::vec3 &fromRef, const glm::vec3 &toDir, const glm::vec3 &toRef) {
  auto basis = [](glm::vec3 dir, glm::vec3 ref) {
    dir = glm::length(dir) > 1e-6f ? glm::normalize(dir) : kUp;
    glm::vec3 z = ref - dir * glm::dot(ref, dir);
    z = glm::length(z) > 1e-5f ? glm::normalize(z) : AnyPerpendicular(dir);
    return glm::mat3(dir, glm::cross(z, dir), z);
  };
  return glm::normalize(glm::quat_cast(basis(toDir, toRef) * glm::transpose(basis(fromDir, fromRef))));
}

// Where the middle joint of a two-bone chain goes (lengths a, b from `start`) to reach `target`
// (moved within reach when it's out of it), bending towards `pole`.
glm::vec3 TwoBone(const glm::vec3 &start, glm::vec3 &target, float a, float b, const glm::vec3 &pole) {
  glm::vec3 d = target - start;
  float dist = glm::length(d);
  const glm::vec3 u = dist > 1e-5f ? d / dist : glm::vec3(0, -1, 0);
  dist = std::clamp(dist, std::abs(a - b) + 1e-4f, a + b - 1e-4f);
  target = start + u * dist;
  const float cosA = std::clamp((a * a + dist * dist - b * b) / (2.0f * a * dist), -1.0f, 1.0f);
  const float sinA = std::sqrt(std::max(0.0f, 1.0f - cosA * cosA));
  glm::vec3 v = pole - u * glm::dot(pole, u);
  v = glm::length(v) > 1e-5f ? glm::normalize(v) : AnyPerpendicular(u);
  return start + u * (a * cosA) + v * (a * sinA);
}

// The bend plane's normal for a chain from `start` towards `end`, bending towards `pole`.
glm::vec3 BendNormal(const glm::vec3 &start, const glm::vec3 &end, const glm::vec3 &pole) {
  glm::vec3 u = end - start;
  u = glm::length(u) > 1e-6f ? glm::normalize(u) : glm::vec3(0, -1, 0);
  glm::vec3 n = glm::cross(u, pole);
  return glm::length(n) > 1e-5f ? glm::normalize(n) : AnyPerpendicular(u);
}

glm::mat4 Compose(const glm::vec3 &p, const glm::quat &r) { return glm::translate(glm::mat4(1.0f), p) * glm::toMat4(r); }

// An entity's transform in the avatar's space (the product of its local transforms up to the root).
glm::mat4 AvatarSpace(Scene &scene, UUID id, UUID root) {
  glm::mat4 m(1.0f);
  for (int depth = 0; id != root && depth < 256; ++depth) {
    Entity e = scene.GetEntityByUUID(id);
    if (!e)
      break;
    m = e.GetComponent<TransformComponent>().GetLocalTransform() * m;
    id = e.GetComponent<RelationshipComponent>().Parent;
  }
  return m;
}

// Places a bone at a pose in the avatar's space (its own scale kept).
void SetPose(Scene &scene, UUID id, UUID root, const glm::vec3 &position, const glm::quat &rotation) {
  Entity e = scene.GetEntityByUUID(id);
  if (!e)
    return;
  const glm::mat4 parent = AvatarSpace(scene, e.GetComponent<RelationshipComponent>().Parent, root);
  glm::vec3 pp, pr, ps;
  Math::DecomposeTransform(parent, pp, pr, ps);
  const glm::quat parentRotation(pr);
  auto &tc = e.GetComponent<TransformComponent>();
  tc.LocalPosition = glm::conjugate(parentRotation) * (position - pp) / glm::max(ps, glm::vec3(1e-6f));
  tc.LocalRotation = glm::eulerAngles(glm::normalize(glm::conjugate(parentRotation) * rotation));
}

bool IsUnder(Scene &scene, UUID id, UUID root) {
  for (int depth = 0; id != 0 && depth < 256; ++depth) {
    if (id == root)
      return true;
    Entity e = scene.GetEntityByUUID(id);
    if (!e)
      return false;
    id = e.GetComponent<RelationshipComponent>().Parent;
  }
  return false;
}

// Something other than the avatar itself between two world points.
bool Blocked(Scene &scene, const glm::vec3 &from, const glm::vec3 &to, UUID root, glm::vec3 *point = nullptr) {
  UUID hit = 0;
  glm::vec3 p, n;
  if (!Physics::Get().RayCast(CatPhysics::Dimension::Three, from, to, hit, p, n))
    return false;
  if (IsUnder(scene, hit, root))
    return false;
  if (point)
    *point = p;
  return true;
}

glm::vec3 Transform(const glm::mat4 &m, const glm::vec3 &p) { return glm::vec3(m * glm::vec4(p, 1.0f)); }
glm::vec3 TransformDirection(const glm::mat4 &m, const glm::vec3 &d) { return glm::vec3(m * glm::vec4(d, 0.0f)); }

} // namespace

const char *AvatarBoneName(AvatarBone bone) { return bone < AvatarBone::Count ? kBoneNames[(size_t)bone] : ""; }

const std::string &AvatarComponent::BoneName(AvatarBone bone) const {
  static const std::array<std::string, (size_t)AvatarBone::Count> defaults = [] {
    std::array<std::string, (size_t)AvatarBone::Count> names;
    for (size_t i = 0; i < names.size(); ++i)
      names[i] = kBoneNames[i];
    return names;
  }();
  const std::string &set = Bones[(size_t)bone];
  return set.empty() ? defaults[(size_t)bone] : set;
}

bool AvatarRig::Build(Entity avatar, const AvatarComponent &component) {
  Scene &scene = *avatar.GetScene();
  const UUID root = avatar.GetUUID();
  *this = AvatarRig();
  m_PalmDirection = glm::length(component.PalmDirection) > 1e-5f ? glm::normalize(component.PalmDirection) : glm::vec3(0, -1, 0);
  m_ElbowDirection = glm::length(component.ElbowDirection) > 1e-5f ? component.ElbowDirection : glm::vec3(0.4f, -1, 0.3f);

  // Every descendant, nearest first: a bone is the first of its name.
  std::vector<Entity> all;
  std::deque<Entity> open{avatar};
  while (!open.empty()) {
    Entity e = open.front();
    open.pop_front();
    if (e != avatar)
      all.push_back(e);
    for (UUID child : e.GetComponent<RelationshipComponent>().Children)
      if (Entity c = scene.GetEntityByUUID(child))
        open.push_back(c);
  }
  auto restOf = [&](Entity e) {
    Bone b;
    b.ID = e.GetUUID();
    glm::vec3 p, r, s;
    Math::DecomposeTransform(AvatarSpace(scene, b.ID, root), p, r, s);
    b.RestPosition = p;
    b.RestRotation = glm::quat(r);
    return b;
  };
  for (size_t i = 0; i < (size_t)AvatarBone::Count; ++i) {
    const std::string &name = component.BoneName((AvatarBone)i);
    for (Entity &e : all)
      if (e.GetName() == name) {
        m_Bones[i] = restOf(e);
        break;
      }
  }
  if (!Has(AvatarBone::Hips) || !Has(AvatarBone::Chest) || !Has(AvatarBone::Head))
    return false;
  // A limb is all three of its bones, or not there.
  for (AvatarBone first : {AvatarBone::LeftUpperArm, AvatarBone::RightUpperArm, AvatarBone::LeftUpperLeg, AvatarBone::RightUpperLeg})
    if (!Has(first) || !Has((AvatarBone)((int)first + 1)) || !Has((AvatarBone)((int)first + 2)))
      for (int k = 0; k < 3; ++k)
        m_Bones[(size_t)first + k] = Bone();

  // Fingers: chains of the hand's children named with the prefix.
  const std::string &prefix = component.FingerPrefix;
  auto isFinger = [&](Entity e) { return !prefix.empty() && e.GetName().rfind(prefix, 0) == 0; };
  for (int side = 0; side < 2; ++side) {
    const AvatarBone hand = side == 0 ? AvatarBone::LeftHand : AvatarBone::RightHand;
    if (!Has(hand))
      continue;
    Entity handEntity = scene.GetEntityByUUID(B(hand).ID);
    for (UUID child : handEntity.GetComponent<RelationshipComponent>().Children) {
      Entity e = scene.GetEntityByUUID(child);
      if (!e || !isFinger(e))
        continue;
      Finger finger;
      std::string name = e.GetName().substr(prefix.size());
      std::transform(name.begin(), name.end(), name.begin(), [](unsigned char ch) { return (char)std::tolower(ch); });
      finger.Kind = name.find("thumb") != std::string::npos   ? FingerKind::Thumb
                    : name.find("index") != std::string::npos ? FingerKind::Index
                                                              : FingerKind::Other;
      for (int depth = 0; e && depth < 8; ++depth) {
        finger.Segments.push_back(restOf(e));
        Entity next;
        for (UUID c : e.GetComponent<RelationshipComponent>().Children)
          if (Entity ce = scene.GetEntityByUUID(c); ce && isFinger(ce)) {
            next = ce;
            break;
          }
        e = next;
      }
      for (size_t k = 0; k < finger.Segments.size(); ++k) {
        glm::vec3 span = k + 1 < finger.Segments.size()
                             ? finger.Segments[k + 1].RestPosition - finger.Segments[k].RestPosition
                             : (k > 0 ? finger.Lengths[k - 1] * 0.8f
                                      : (finger.Segments[k].RestPosition - B(hand).RestPosition) * 0.6f);
        if (glm::length(span) < 1e-4f)
          span = glm::vec3(0.0f, -0.02f, 0.0f);
        finger.Lengths.push_back(span);
      }
      m_Fingers[side].push_back(std::move(finger));
    }
    // A tracked hand faces -Z, palm in, fingers forward: the turn that puts the hand as made there.
    const int s = side == 0 ? -1 : 1;
    glm::vec3 fingers{0.0f};
    for (const Finger &f : m_Fingers[side])
      fingers += f.Segments[0].RestPosition - B(hand).RestPosition;
    const AvatarBone lower = (AvatarBone)((int)hand - 1);
    if (glm::length(fingers) < 1e-5f)
      fingers = B(hand).RestPosition - B(lower).RestPosition;
    if (glm::length(fingers) < 1e-5f)
      fingers = glm::vec3((float)s, 0, 0);
    m_HandOffset[side] = FrameRotation(fingers, Mirror(m_PalmDirection, s), kForward, glm::vec3((float)-s, 0, 0));
  }
  m_MaxCurl = glm::radians(std::clamp(component.MaxFingerCurl, 0.0f, 180.0f));

  // As made, for sizing: the object's own scale and the upper arms' (less whatever size they were
  // last given, should it be built again while sized).
  m_Made = m_Bones;
  m_MadeFingers = m_Fingers;
  m_RootScale = avatar.GetComponent<TransformComponent>().LocalScale / std::max(component.AppliedScale, 1e-3f);
  for (int side = 0; side < 2; ++side) {
    const AvatarBone upper = side == 0 ? AvatarBone::LeftUpperArm : AvatarBone::RightUpperArm;
    if (Entity e = Has(upper) ? scene.GetEntityByUUID(B(upper).ID) : Entity{})
      m_UpperArmScale[side] = e.GetComponent<TransformComponent>().LocalScale / std::max(component.AppliedArmScale, 1e-3f);
  }
  m_ArmScale = 1.0f;
  return true;
}

void AvatarRig::SizeArms(Scene &scene, float armScale) {
  for (int side = 0; side < 2; ++side) {
    const AvatarBone upper = side == 0 ? AvatarBone::LeftUpperArm : AvatarBone::RightUpperArm;
    if (!Has(upper))
      continue;
    // Everything past the shoulder, as made, stretched from it.
    const glm::vec3 shoulder = m_Made[(size_t)upper].RestPosition;
    auto stretch = [&](const glm::vec3 &p) { return shoulder + (p - shoulder) * armScale; };
    for (int k = 1; k < 3; ++k)
      m_Bones[(size_t)upper + k].RestPosition = stretch(m_Made[(size_t)upper + k].RestPosition);
    for (size_t f = 0; f < m_Fingers[side].size(); ++f) {
      Finger &finger = m_Fingers[side][f];
      const Finger &made = m_MadeFingers[side][f];
      for (size_t k = 0; k < finger.Segments.size(); ++k) {
        finger.Segments[k].RestPosition = stretch(made.Segments[k].RestPosition);
        finger.Lengths[k] = made.Lengths[k] * armScale;
      }
    }
    // (the arm's own parts scale with it; their places are set by the solve)
    if (Entity e = scene.GetEntityByUUID(B(upper).ID))
      e.GetComponent<TransformComponent>().LocalScale = m_UpperArmScale[side] * armScale;
  }
  m_ArmScale = armScale;
}

bool AvatarRig::Arm(Entity avatar, int side, glm::vec3 &shoulder, float &reach) const {
  const AvatarBone upper = side < 0 ? AvatarBone::LeftUpperArm : AvatarBone::RightUpperArm;
  if (!Has(upper))
    return false;
  // (where the shoulder sits on the chest, not where it was drawn after the hand last frame)
  const glm::mat4 toWorld = avatar.GetWorldTransform();
  const AvatarBone chest = AvatarBone::Chest;
  Entity chestEntity = avatar.GetScene()->GetEntityByUUID(B(chest).ID);
  if (!chestEntity)
    return false;
  glm::vec3 cp, cr, cs;
  Math::DecomposeTransform(glm::inverse(toWorld) * chestEntity.GetWorldTransform(), cp, cr, cs);
  const glm::quat chestTurn = glm::quat(cr) * glm::conjugate(B(chest).RestRotation);
  shoulder = Transform(toWorld, cp + chestTurn * (B(upper).RestPosition - B(chest).RestPosition));
  const glm::vec3 u = B(upper).RestPosition, l = B((AvatarBone)((int)upper + 1)).RestPosition,
                  h = B((AvatarBone)((int)upper + 2)).RestPosition;
  reach = (glm::length(l - u) + glm::length(h - l)) * (1.0f + kShoulderReach) * glm::length(glm::vec3(toWorld[0]));
  return true;
}

bool AvatarRig::Measures(float &headHeight, float &armReach, float &shoulders, float &shoulderHeight) const {
  if (!Has(AvatarBone::LeftUpperArm) || !Has(AvatarBone::RightUpperArm))
    return false;
  const float scale = m_RootScale.x;
  auto made = [&](AvatarBone b) { return m_Made[(size_t)b].RestPosition; };
  headHeight = made(AvatarBone::Head).y * m_RootScale.y;
  armReach = 0.5f * scale *
             (glm::length(made(AvatarBone::LeftLowerArm) - made(AvatarBone::LeftUpperArm)) +
              glm::length(made(AvatarBone::LeftHand) - made(AvatarBone::LeftLowerArm)) +
              glm::length(made(AvatarBone::RightLowerArm) - made(AvatarBone::RightUpperArm)) +
              glm::length(made(AvatarBone::RightHand) - made(AvatarBone::RightLowerArm)));
  shoulders = glm::length(made(AvatarBone::LeftUpperArm) - made(AvatarBone::RightUpperArm)) * scale;
  shoulderHeight = 0.5f * (made(AvatarBone::LeftUpperArm).y + made(AvatarBone::RightUpperArm).y) * m_RootScale.y;
  return true;
}

bool AvatarRig::StillValid(Scene &scene) const {
  for (const Bone &b : m_Bones)
    if (b.ID != 0 && !scene.GetEntityByUUID(b.ID))
      return false;
  for (const auto &fingers : m_Fingers)
    for (const Finger &f : fingers)
      for (const Bone &b : f.Segments)
        if (!scene.GetEntityByUUID(b.ID))
          return false;
  return true;
}

void AvatarRig::Solve(Entity avatar, AvatarComponent &c, float dt) {
  if (!c.Tracked)
    return;
  Scene &scene = *avatar.GetScene();
  const UUID root = avatar.GetUUID();
  const AvatarTracking &t = c.Tracking;

  // The person's size: the whole body scaled (about its feet), the arms stretched on top.
  const float size = std::clamp(t.Scale, 0.25f, 4.0f), armSize = std::clamp(t.ArmScale, 0.5f, 2.0f);
  if (std::abs(size - c.AppliedScale) > 1e-4f || !m_HasLastHips)
    avatar.GetComponent<TransformComponent>().LocalScale = m_RootScale * size;
  c.AppliedScale = size;
  if (std::abs(armSize - m_ArmScale) > 1e-4f)
    SizeArms(scene, armSize);
  c.AppliedArmScale = armSize;
  const glm::mat4 toWorld = avatar.GetWorldTransform();
  const glm::mat4 toAvatar = glm::inverse(toWorld);

  // The body turns with the head: slowly, and at once past the angle it may turn by itself.
  const float headYaw = YawOf(t.HeadRotation);
  if (!m_BodyYawSet) {
    m_BodyYaw = headYaw;
    m_BodyYawSet = true;
  }
  const float limit = glm::radians(std::clamp(c.BodyTurnAngle, 0.0f, 180.0f));
  float diff = WrapAngle(headYaw - m_BodyYaw);
  if (std::abs(diff) > limit)
    m_BodyYaw += diff - std::copysign(limit, diff);
  diff = WrapAngle(headYaw - m_BodyYaw);
  m_BodyYaw = WrapAngle(m_BodyYaw + diff * (1.0f - std::exp(-dt * 0.8f)));
  const glm::quat body = Yaw(m_BodyYaw);

  // Spine: upright under the head, the hips drawn a little towards the feet (a lean), the chest
  // reaching for the head; then all of it moved so the head is exactly where it's tracked.
  const Bone &hipsB = B(AvatarBone::Hips), &chestB = B(AvatarBone::Chest), &headB = B(AvatarBone::Head);
  glm::vec3 hips = t.HeadPosition - body * (headB.RestPosition - hipsB.RestPosition);
  int planted = 0;
  glm::vec3 feet{0.0f};
  for (const Foot &f : m_Feet)
    if (f.Placed) {
      feet += Transform(toAvatar, f.Planted);
      ++planted;
    }
  if (planted > 0) {
    feet /= (float)planted;
    hips.x += (feet.x - hips.x) * 0.1f;
    hips.z += (feet.z - hips.z) * 0.1f;
  }
  glm::vec3 chest = hips + body * (chestB.RestPosition - hipsB.RestPosition);
  const glm::vec3 neckRest = headB.RestPosition - chestB.RestPosition;
  const glm::quat facing = glm::slerp(body, Yaw(headYaw), 0.5f);
  const glm::quat chestTurn = FrameRotation(neckRest, kForward, t.HeadPosition - chest, facing * kForward);
  const glm::vec3 miss = t.HeadPosition - (chest + chestTurn * neckRest);
  hips += miss;
  chest += miss;
  SetPose(scene, hipsB.ID, root, hips, body * hipsB.RestRotation);
  SetPose(scene, chestB.ID, root, chest, chestTurn * chestB.RestRotation);
  SetPose(scene, headB.ID, root, t.HeadPosition, t.HeadRotation * headB.RestRotation);

  // Arms.
  if (Has(AvatarBone::LeftUpperArm))
    SolveArm(scene, -1, chest + chestTurn * (B(AvatarBone::LeftUpperArm).RestPosition - chestB.RestPosition), chestTurn,
             t.LeftPosition, t.LeftRotation, Curls(t.LeftGrip, t.LeftThumb, t.LeftIndex), toWorld, root);
  if (Has(AvatarBone::RightUpperArm))
    SolveArm(scene, 1, chest + chestTurn * (B(AvatarBone::RightUpperArm).RestPosition - chestB.RestPosition), chestTurn,
             t.RightPosition, t.RightRotation, Curls(t.RightGrip, t.RightThumb, t.RightIndex), toWorld, root);

  // Legs: how fast the body goes (along the ground), so steps land where it's going.
  const glm::vec3 hipsWorld = Transform(toWorld, hips);
  if (m_HasLastHips && dt > 1e-5f) {
    glm::vec3 v = (hipsWorld - m_LastHips) / dt;
    v -= glm::normalize(TransformDirection(toWorld, kUp)) * glm::dot(v, glm::normalize(TransformDirection(toWorld, kUp)));
    if (glm::length(v) > 8.0f)
      v = glm::vec3(0.0f); // (a teleport, not a walk)
    m_Velocity += (v - m_Velocity) * (1.0f - std::exp(-dt * 10.0f));
  }
  m_LastHips = hipsWorld;
  m_HasLastHips = true;
  if (Has(AvatarBone::LeftUpperLeg))
    SolveLeg(scene, -1, hips + body * (B(AvatarBone::LeftUpperLeg).RestPosition - hipsB.RestPosition), body, toWorld,
             toAvatar, hips, root, dt, c);
  if (Has(AvatarBone::RightUpperLeg))
    SolveLeg(scene, 1, hips + body * (B(AvatarBone::RightUpperLeg).RestPosition - hipsB.RestPosition), body, toWorld,
             toAvatar, hips, root, dt, c);
}

void AvatarRig::SolveArm(Scene &scene, int side, const glm::vec3 &shoulderRest, const glm::quat &chest, const glm::vec3 &target,
                         const glm::quat &targetRotation, const glm::vec3 &curls, const glm::mat4 &toWorld, UUID root) {
  const int i = side < 0 ? 0 : 1;
  const Bone &upper = B(side < 0 ? AvatarBone::LeftUpperArm : AvatarBone::RightUpperArm);
  const Bone &lower = B(side < 0 ? AvatarBone::LeftLowerArm : AvatarBone::RightLowerArm);
  const Bone &hand = B(side < 0 ? AvatarBone::LeftHand : AvatarBone::RightHand);
  const float a = glm::length(lower.RestPosition - upper.RestPosition);
  const float b = glm::length(hand.RestPosition - lower.RestPosition);
  const glm::vec3 poleRest = Mirror(m_ElbowDirection, side);
  const glm::vec3 pole = chest * poleRest;

  // (out of the arm's reach: the shoulder comes some of the way)
  glm::vec3 shoulder = shoulderRest;
  if (const float over = glm::distance(shoulder, target) - (a + b); over > 0.0f)
    shoulder += glm::normalize(target - shoulder) * std::min(over, (a + b) * kShoulderReach);
  glm::vec3 reach = target;
  const glm::vec3 elbow = TwoBone(shoulder, reach, a, b, pole);
  const glm::vec3 nRest = BendNormal(upper.RestPosition, hand.RestPosition, poleRest);
  const glm::vec3 n = BendNormal(shoulder, reach, pole);
  SetPose(scene, upper.ID, root, shoulder,
          FrameRotation(lower.RestPosition - upper.RestPosition, nRest, elbow - shoulder, n) * upper.RestRotation);
  SetPose(scene, lower.ID, root, elbow,
          FrameRotation(hand.RestPosition - lower.RestPosition, nRest, reach - elbow, n) * lower.RestRotation);
  const glm::quat handRotation = glm::normalize(targetRotation * m_HandOffset[i] * hand.RestRotation);
  SetPose(scene, hand.ID, root, reach, handRotation);
  CurlFingers(scene, side, reach, handRotation, curls, toWorld, root);
}

void AvatarRig::CurlFingers(Scene &scene, int side, const glm::vec3 &handPosition, const glm::quat &handRotation, const glm::vec3 &curls,
                            const glm::mat4 &toWorld, UUID root) {
  const int i = side < 0 ? 0 : 1;
  const Bone &hand = B(side < 0 ? AvatarBone::LeftHand : AvatarBone::RightHand);
  const glm::quat handTurn = handRotation * glm::conjugate(hand.RestRotation); // as made -> now
  const glm::vec3 palm = Mirror(m_PalmDirection, side);
  constexpr int kSteps = 6;
  for (const Finger &finger : m_Fingers[i]) {
    const float curl = finger.Kind == FingerKind::Thumb ? curls.x : finger.Kind == FingerKind::Index ? curls.y : curls.z;
    const float maxCurl = std::clamp(curl, 0.0f, 1.0f) * m_MaxCurl;
    glm::quat turn = handTurn;
    glm::vec3 joint = handPosition + handTurn * (finger.Segments[0].RestPosition - hand.RestPosition);
    for (size_t k = 0; k < finger.Segments.size(); ++k) {
      const glm::vec3 span = finger.Lengths[k];
      glm::vec3 axis = glm::cross(span, palm);
      axis = glm::length(axis) > 1e-6f ? glm::normalize(axis) : AnyPerpendicular(span);
      // Bends as far as the grip says, short of anything it would go into.
      glm::quat bent = turn;
      if (maxCurl > 1e-4f) {
        const glm::vec3 worldJoint = Transform(toWorld, joint);
        for (int step = 1; step <= kSteps; ++step) {
          const glm::quat tryTurn = glm::angleAxis(maxCurl * (float)step / kSteps, turn * axis) * turn;
          const glm::vec3 tip = joint + tryTurn * (span * 1.15f);
          if (Blocked(scene, worldJoint, Transform(toWorld, tip), root))
            break;
          bent = tryTurn;
        }
      }
      turn = bent;
      SetPose(scene, finger.Segments[k].ID, root, joint, glm::normalize(turn * finger.Segments[k].RestRotation));
      joint += turn * span;
    }
  }
}

void AvatarRig::SolveLeg(Scene &scene, int side, const glm::vec3 &hip, const glm::quat &body, const glm::mat4 &toWorld,
                         const glm::mat4 &toAvatar, const glm::vec3 &hips, UUID root, float dt, const AvatarComponent &c) {
  const int i = side < 0 ? 0 : 1;
  Foot &foot = m_Feet[i];
  const Foot &other = m_Feet[1 - i];
  const Bone &upper = B(side < 0 ? AvatarBone::LeftUpperLeg : AvatarBone::RightUpperLeg);
  const Bone &lower = B(side < 0 ? AvatarBone::LeftLowerLeg : AvatarBone::RightLowerLeg);
  const Bone &footB = B(side < 0 ? AvatarBone::LeftFoot : AvatarBone::RightFoot);
  const float scale = glm::length(glm::vec3(toWorld[0]));

  // Where the foot belongs: under its hip, on the ground (or level with the avatar's origin).
  const glm::vec3 offset = body * (footB.RestPosition - B(AvatarBone::Hips).RestPosition);
  glm::vec3 ideal{hips.x + offset.x, 0.0f, hips.z + offset.z};
  glm::vec3 ground;
  const glm::vec3 probeTop = Transform(toWorld, {ideal.x, std::max(hips.y, 0.5f), ideal.z});
  const glm::vec3 probeBottom = Transform(toWorld, {ideal.x, -1.0f, ideal.z});
  if (Blocked(scene, probeTop, probeBottom, root, &ground))
    ideal.y = Transform(toAvatar, ground).y;
  const glm::vec3 idealWorld = Transform(toWorld, ideal);
  const glm::vec3 forwardWorld = glm::normalize(TransformDirection(toWorld, body * kForward));

  const float stepDistance = std::max(c.StepDistance, 0.01f) * scale;
  // Where it's going: under the body a moment from now (half a step on), so a walking body's feet
  // keep up instead of trailing it. Faster, the steps come quicker too.
  const float speed = glm::length(m_Velocity);
  const float duration = std::max(c.StepDuration, 0.02f) / (1.0f + speed / std::max(scale, 1e-3f) * 0.6f);
  const glm::vec3 lead = m_Velocity * (duration * 1.5f);
  if (!foot.Placed || glm::distance(foot.Planted, idealWorld) > stepDistance * 6.0f) {
    // (First placed, or the avatar moved too far to walk it: there at once.)
    foot = Foot();
    foot.Planted = idealWorld;
    foot.PlantedForward = forwardWorld;
    foot.Placed = true;
  } else if (foot.Step < 0.0f) {
    const glm::vec3 apart = idealWorld - foot.Planted;
    const float far = glm::length(apart + lead);
    const float turned = std::abs(WrapAngle(YawOf(TransformDirection(toAvatar, forwardWorld)) -
                                            YawOf(TransformDirection(toAvatar, foot.PlantedForward))));
    // Off where it belongs a little, standing still a moment: it tidies up under the body.
    foot.Off = glm::length(apart) > stepDistance * 0.5f ? foot.Off + dt : 0.0f;
    const bool due = far > stepDistance || turned > glm::radians(30.0f) || foot.Off > 0.6f;
    // One foot at a time, the one further behind first; the other may lift once this one is half
    // way, and a foot left well behind goes at once.
    const bool otherDown = other.Step < 0.0f;
    const bool turn = otherDown ? glm::length(apart) >= other.Behind - 1e-4f : other.Step > 0.5f;
    if (due && (turn || far > stepDistance * 2.5f)) {
      foot.Step = 0.0f;
      foot.Off = 0.0f;
      foot.Duration = duration;
      foot.From = foot.Planted;
      foot.FromForward = foot.PlantedForward;
      foot.To = idealWorld + lead;
      foot.ToForward = forwardWorld;
    }
  }
  foot.Behind = glm::distance(foot.Planted, idealWorld);
  glm::vec3 placed = foot.Planted, facing = foot.PlantedForward;
  if (foot.Step >= 0.0f) {
    // (the landing kept up with the body while it's in the air)
    foot.To += (idealWorld + lead - foot.To) * std::min(1.0f, dt * 8.0f);
    foot.Step = std::min(1.0f, foot.Step + dt / foot.Duration);
    const float s = foot.Step * foot.Step * (3.0f - 2.0f * foot.Step);
    placed = glm::mix(foot.From, foot.To, s) + TransformDirection(toWorld, kUp) * (c.StepHeight * std::sin(foot.Step * glm::pi<float>()));
    facing = glm::normalize(glm::mix(foot.FromForward, foot.ToForward, s));
    if (foot.Step >= 1.0f) {
      foot.Planted = foot.To;
      foot.PlantedForward = foot.ToForward;
      foot.Step = -1.0f;
      placed = foot.Planted;
      facing = foot.PlantedForward;
    }
  }

  const glm::vec3 local = Transform(toAvatar, placed);
  const glm::quat footTurn = Yaw(YawOf(TransformDirection(toAvatar, facing)));
  glm::vec3 target = local + glm::vec3(0.0f, footB.RestPosition.y, 0.0f);
  const float a = glm::length(lower.RestPosition - upper.RestPosition);
  const float b = glm::length(footB.RestPosition - lower.RestPosition);
  const glm::vec3 poleRest = Mirror({0.1f, 0.0f, -1.0f}, side);
  const glm::vec3 pole = glm::slerp(body, footTurn, 0.5f) * poleRest;
  const glm::vec3 knee = TwoBone(hip, target, a, b, pole);
  const glm::vec3 nRest = BendNormal(upper.RestPosition, footB.RestPosition, poleRest);
  const glm::vec3 n = BendNormal(hip, target, pole);
  SetPose(scene, upper.ID, root, hip, FrameRotation(lower.RestPosition - upper.RestPosition, nRest, knee - hip, n) * upper.RestRotation);
  SetPose(scene, lower.ID, root, knee, FrameRotation(footB.RestPosition - lower.RestPosition, nRest, target - knee, n) * lower.RestRotation);
  SetPose(scene, footB.ID, root, target, footTurn * footB.RestRotation);
}

void SetAvatarTracking(Entity avatar, const glm::vec3 *positions, const glm::quat *rotations, const bool *given) {
  auto &a = avatar.GetComponent<AvatarComponent>();
  const glm::mat4 toAvatar = glm::inverse(avatar.GetWorldTransform());
  glm::vec3 p, r, s;
  Math::DecomposeTransform(avatar.GetWorldTransform(), p, r, s);
  const glm::quat inverseTurn = glm::conjugate(glm::quat(r));
  glm::vec3 *outP[3] = {&a.Tracking.HeadPosition, &a.Tracking.LeftPosition, &a.Tracking.RightPosition};
  glm::quat *outR[3] = {&a.Tracking.HeadRotation, &a.Tracking.LeftRotation, &a.Tracking.RightRotation};
  for (int i = 0; i < 3; ++i) {
    if (!given[i])
      continue;
    *outP[i] = glm::vec3(toAvatar * glm::vec4(positions[i], 1.0f));
    *outR[i] = glm::normalize(inverseTurn * rotations[i]);
  }
  a.Tracked = true;
}

} // namespace CatEngine
