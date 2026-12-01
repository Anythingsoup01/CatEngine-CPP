#pragma once

#include "CatScriptCore/InternalCalls/InternalCalls.h"
#include "CatScriptCore/Scene/Component/Property.h"

#include <cstdint>

namespace CatEngine {

// A circle-shaped 2D physics collider.
struct CircleCollider2D {
  // Whether it belongs to an object (one from a missing component or field is empty).
  explicit operator bool() const { return m_EntityID != 0; }
public:
  CircleCollider2D() = default;
  CircleCollider2D(uint64_t entityID) : m_EntityID(entityID) {}

  Property<Vector2> offset() const { return {m_EntityID, CircleCollider2D_GetOffset, CircleCollider2D_SetOffset}; }
  Property<float> radius() const { return {m_EntityID, CircleCollider2D_GetRadius, CircleCollider2D_SetRadius}; }
  Property<float> density() const { return {m_EntityID, CircleCollider2D_GetDensity, CircleCollider2D_SetDensity}; }
  Property<float> friction() const { return {m_EntityID, CircleCollider2D_GetFriction, CircleCollider2D_SetFriction}; }
  Property<float> restitution() const { return {m_EntityID, CircleCollider2D_GetRestitution, CircleCollider2D_SetRestitution}; }
  Property<float> restitution_threshold() const { return {m_EntityID, CircleCollider2D_GetRestitutionThreshold, CircleCollider2D_SetRestitutionThreshold}; }
  static constexpr const char *TypeName = "CircleCollider2D";
  uint64_t GetEntityID() const { return m_EntityID; }
  // Every field as (name, value), for printing (see Core/Formatter.h).
  template <typename F> void ForEachField(F &&field) const {
    field("offset", offset());
    field("radius", radius());
    field("density", density());
    field("friction", friction());
    field("restitution", restitution());
    field("restitution_threshold", restitution_threshold());
  }

private:
  uint64_t m_EntityID = 0;
};

} // namespace CatEngine
