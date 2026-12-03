#pragma once

#include "CatEngine/Core/UUID.h"
#include "CatEngine/Scene/Components/Avatar/AvatarComponent.h"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <array>
#include <vector>

namespace CatEngine {

class Entity;
class Scene;

// ---------------------------------------------------------------------------------------------
// One avatar's pose solver (AvatarComponent): its bones as made, its feet and its body's turn.
// Everything is solved in the avatar's own space (its root's), so moving, turning or scaling the
// avatar's object carries the whole body; planted feet stay where they are in the world.
// ---------------------------------------------------------------------------------------------
// World poses (head, left hand, right hand; only those `given`) as the avatar's tracking: in its own
// space, and marked tracked.
void SetAvatarTracking(Entity avatar, const glm::vec3 *positions, const glm::quat *rotations, const bool *given);

class AvatarRig {
public:
  // Finds the bones and records how they were made. False (and the avatar left alone) when the
  // spine (Hips, Chest, Head) isn't all there.
  bool Build(Entity avatar, const AvatarComponent &component);
  // Whether the bones it found are all still there.
  bool StillValid(Scene &scene) const;
  // Poses the bones from component.Tracking (nothing while it has none).
  void Solve(Entity avatar, const AvatarComponent &component, float dt);

private:
  struct Bone {
    UUID ID = 0;
    glm::vec3 RestPosition{0.0f}; // avatar space, as made
    glm::quat RestRotation{1, 0, 0, 0};
  };
  enum class FingerKind { Other, Thumb, Index };
  struct Finger {
    FingerKind Kind = FingerKind::Other; // (from its name: "...Thumb...", "...Index...")
    std::vector<Bone> Segments;      // base to tip
    std::vector<glm::vec3> Lengths;  // each segment's span to the next (the tip's: the one before's), as made
  };
  struct Foot {
    glm::vec3 Planted{0.0f}, From{0.0f}, To{0.0f}; // world
    glm::vec3 PlantedForward{0, 0, -1}, FromForward{0, 0, -1}, ToForward{0, 0, -1}; // world
    float Step = -1.0f;   // 0..1 while stepping
    float Behind = 0.0f;  // how far from where it belongs (world), last solved
    bool Placed = false;
  };

  bool Has(AvatarBone bone) const { return m_Bones[(size_t)bone].ID != 0; }
  const Bone &B(AvatarBone bone) const { return m_Bones[(size_t)bone]; }
  void SolveArm(Scene &scene, int side, const glm::vec3 &shoulder, const glm::quat &chest, const glm::vec3 &target,
                const glm::quat &targetRotation, const glm::vec3 &curls, const glm::mat4 &toWorld, UUID root);
  void SolveLeg(Scene &scene, int side, const glm::vec3 &hip, const glm::quat &body, const glm::mat4 &toWorld,
                const glm::mat4 &toAvatar, const glm::vec3 &hips, UUID root, float dt, const AvatarComponent &c);
  // curls: the thumb's, the index's and the other fingers' (0 open .. 1 closed).
  void CurlFingers(Scene &scene, int side, const glm::vec3 &hand, const glm::quat &handRotation, const glm::vec3 &curls,
                   const glm::mat4 &toWorld, UUID root);

  std::array<Bone, (size_t)AvatarBone::Count> m_Bones{};
  std::array<std::vector<Finger>, 2> m_Fingers; // left, right
  std::array<glm::quat, 2> m_HandOffset{glm::quat(1, 0, 0, 0), glm::quat(1, 0, 0, 0)}; // tracked hand -> bone as made
  std::array<Foot, 2> m_Feet;
  glm::vec3 m_PalmDirection{0, -1, 0}, m_ElbowDirection{0.4f, -1, 0.3f};
  float m_MaxCurl = 1.4f;
  float m_BodyYaw = 0.0f;
  bool m_BodyYawSet = false;
};

} // namespace CatEngine
