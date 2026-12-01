#pragma once

#include "CatScriptCore/InternalCalls/InternalCalls.h"
#include "CatScriptCore/Types/Types.h"

namespace CatEngine {

// A 3D physics body (its shape from the object's 3D colliders).
struct Rigidbody3D {
  // Whether it belongs to an object (one from a missing component or field is empty).
  explicit operator bool() const { return m_EntityID != 0; }
public:
  Rigidbody3D() = default;
  Rigidbody3D(uint64_t entityID) : m_EntityID(entityID) {}
  static constexpr const char *TypeName = "Rigidbody3D";
  uint64_t GetEntityID() const { return m_EntityID; }
  template <typename F> void ForEachField(F &&) const {}

  // At the centre of mass, or (At) at a point in the world.
  void ApplyForce(Vector3 force, bool wake = true) { Rigidbody3D_ApplyForce(m_EntityID, &force, nullptr, wake); }
  void ApplyForceAt(Vector3 force, Vector3 point, bool wake = true) { Rigidbody3D_ApplyForce(m_EntityID, &force, &point, wake); }
  void ApplyImpulse(Vector3 impulse, bool wake = true) { Rigidbody3D_ApplyImpulse(m_EntityID, &impulse, nullptr, wake); }
  void ApplyImpulseAt(Vector3 impulse, Vector3 point, bool wake = true) { Rigidbody3D_ApplyImpulse(m_EntityID, &impulse, &point, wake); }
  void ApplyTorque(Vector3 torque, bool wake = true) { Rigidbody3D_ApplyTorque(m_EntityID, &torque, wake); }

  void SetVelocity(Vector3 linear, Vector3 angular = {}) { Rigidbody3D_SetVelocity(m_EntityID, &linear, &angular); }
  Vector3 GetVelocity() const {
    Vector3 linear, angular;
    Rigidbody3D_GetVelocity(m_EntityID, &linear, &angular);
    return linear;
  }
  Vector3 GetAngularVelocity() const {
    Vector3 linear, angular;
    Rigidbody3D_GetVelocity(m_EntityID, &linear, &angular);
    return angular;
  }

private:
  uint64_t m_EntityID = 0;
};

} // namespace CatEngine
