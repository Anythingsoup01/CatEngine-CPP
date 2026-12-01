#pragma once

#include "CatScriptCore/InternalCalls/InternalCalls.h"
#include "CatScriptCore/Scene/Component/Property.h"

#include <cstdint>

namespace CatEngine {

// A box-shaped 3D collider (its Size: half extents, times the object's scale).
// Changing a property while the game runs rebuilds its body.
struct BoxCollider3D {
  // Whether it belongs to an object (one from a missing component or field is empty).
  explicit operator bool() const { return m_EntityID != 0; }
public:
  BoxCollider3D() = default;
  BoxCollider3D(uint64_t entityID) : m_EntityID(entityID) {}
  static constexpr const char *TypeName = "BoxCollider3D";
  uint64_t GetEntityID() const { return m_EntityID; }
  template <typename F> void ForEachField(F &&f) const {
    f("size", size());
    f("rotation", rotation());
    f("offset", offset());
    f("isTrigger", isTrigger());
    f("density", density());
    f("friction", friction());
    f("restitution", restitution());
  }

  Property<Vector3> size() const { return {m_EntityID, BoxCollider3D_GetSize, BoxCollider3D_SetSize}; }
  Property<Vector3> rotation() const { return {m_EntityID, BoxCollider3D_GetRotation, BoxCollider3D_SetRotation}; }
  Property<Vector3> offset() const { return {m_EntityID, BoxCollider3D_GetOffset, BoxCollider3D_SetOffset}; }
  Property<bool> isTrigger() const { return {m_EntityID, BoxCollider3D_GetIsTrigger, BoxCollider3D_SetIsTrigger}; }
  Property<float> density() const { return {m_EntityID, BoxCollider3D_GetDensity, BoxCollider3D_SetDensity}; }
  Property<float> friction() const { return {m_EntityID, BoxCollider3D_GetFriction, BoxCollider3D_SetFriction}; }
  Property<float> restitution() const { return {m_EntityID, BoxCollider3D_GetRestitution, BoxCollider3D_SetRestitution}; }

private:
  uint64_t m_EntityID = 0;
};

} // namespace CatEngine
