#pragma once

#include "PhysicsBackends.h"

#include "CatEngine/Core/TimeStep.h"
#include "CatEngine/Core/UUID.h"

#include <glm/glm.hpp>

#include <functional>
#include <mutex>
#include <unordered_map>

namespace CatEngine {

class Scene;
class Entity;

// ---------------------------------------------------------------------------------------------
// Physics: the running scene's simulation, through CatPhysics backends: a 2D world
// (Rigidbody2D + Box / Circle Collider 2D) and a 3D world (Rigidbody3D + Box / Sphere / Capsule /
// Mesh Collider 3D), each run by the engine the project picked (PhysicsSettings).
//
// Bodies are made from the components when play (or simulate) starts, step at the fixed time
// step, and write their transforms back. A collider changed while running (RuntimeDirty) has its
// body rebuilt (keeping its motion). SwitchBackend changes engine while running: every body's
// state is read out of the old world and built again in the new one.
// ---------------------------------------------------------------------------------------------
class Physics {
public:
  static Physics &Get();

  void Start(Scene *context);
  void Update(Time ts);
  void Stop();
  bool IsRunning() const { return m_Context != nullptr; }

  // The engine running a dimension now ("": none could be loaded).
  const std::string &GetBackend(CatPhysics::Dimension dimension) const;
  // Another engine for a dimension, now if running (the bodies carry on where they were).
  bool SwitchBackend(CatPhysics::Dimension dimension, const std::string &name);
  void SetGravity(CatPhysics::Dimension dimension, const glm::vec3 &gravity);
  glm::vec3 GetGravity(CatPhysics::Dimension dimension) const;

  // An entity's body (by its Rigidbody2D or Rigidbody3D). `point` in the world; null: the centre.
  void ApplyForce(const Entity &entity, const glm::vec3 &force, const glm::vec3 *point, bool wake);
  void ApplyImpulse(const Entity &entity, const glm::vec3 &impulse, const glm::vec3 *point, bool wake);
  void ApplyTorque(const Entity &entity, const glm::vec3 &torque, bool wake);
  void SetVelocity(const Entity &entity, const glm::vec3 &linear, const glm::vec3 &angular);
  // The body made again now from its components (its Type changed, say), where its transform
  // is, moving at `linear` / `angular` (the network handing an object to this peer).
  void RebuildMoving(const Entity &entity, const glm::vec3 &linear, const glm::vec3 &angular);
  bool GetState(const Entity &entity, CatPhysics::BodyState &state) const;
  // Whether the entity's body is touching another body now (solid contacts; sensors don't count).
  bool IsTouching(const Entity &entity) const;

  // The nearest body along from -> to (the entity it belongs to, the point and normal).
  bool RayCast(CatPhysics::Dimension dimension, const glm::vec3 &from, const glm::vec3 &to, UUID &entity, glm::vec3 &point,
               glm::vec3 &normal) const;

  // The scripts are about to unload: engines they registered go (a world running on one moves
  // to the project's engine first, its bodies carrying on).
  void OnScriptsUnloading();

  // An entity (or its colliders) turned on or off while running: applied before the next step.
  void EnableCollider(const Entity &entity, bool enable);
  void EnableRigidbody(const Entity &entity, bool enable);

private:
  struct Space {
    CatPhysics::Dimension Dimension = CatPhysics::Dimension::Two;
    std::string BackendName;
    CatPhysics::Backend *Backend = nullptr;
    std::unique_ptr<CatPhysics::World> World;
    std::unordered_map<UUID, CatPhysics::BodyId> Bodies; // entity -> body
    // Each body's transform as physics last wrote it (local position, rotation): one that differs
    // before the next step was moved by a script or the editor, and its body goes there.
    std::unordered_map<UUID, std::pair<glm::vec3, glm::vec3>> Written;
    int SubSteps = 1;
  };
  Space &SpaceOf(CatPhysics::Dimension dimension) { return dimension == CatPhysics::Dimension::Two ? m_2D : m_3D; }
  const Space &SpaceOf(CatPhysics::Dimension dimension) const { return dimension == CatPhysics::Dimension::Two ? m_2D : m_3D; }
  // The space an entity's body is in (null: it has none).
  Space *SpaceFor(const Entity &entity);
  const Space *SpaceFor(const Entity &entity) const;

  bool OpenWorld(Space &space, const std::string &name, const glm::vec3 &gravity);
  bool Describe(const Space &space, Entity entity, CatPhysics::BodyDesc &desc) const;
  void Build(Space &space, Entity entity, const CatPhysics::BodyState *state = nullptr);
  void Rebuild(Space &space, Entity entity);
  void WriteBack(Space &space);
  void PushMoved(Space &space);
  void RebuildDirty();
  void RunCommands();

private:
  Scene *m_Context = nullptr;
  Space m_2D, m_3D;
  std::unordered_map<uint64_t, int> m_Touching; // bodies (by entity) and how many they touch
  std::vector<std::function<void()>> m_Commands;
  std::mutex m_CommandsMutex;
};

} // namespace CatEngine
