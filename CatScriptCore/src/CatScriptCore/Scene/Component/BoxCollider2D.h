#pragma once

#include "CatScriptCore/InternalCalls/InternalCalls.h"
#include "CatScriptCore/Scene/Component/Property.h"

#include <cstdint>

namespace CatEngine {

// A box-shaped 2D physics collider.
struct BoxCollider2D {
  // Whether it belongs to an object (one from a missing component or field is empty).
  explicit operator bool() const { return m_EntityID != 0; }
public:
  BoxCollider2D() = default;
  BoxCollider2D(uint64_t entityID) : m_EntityID(entityID) {}

  Property<Vector2> offset() const { return {m_EntityID, BoxCollider2D_GetOffset, BoxCollider2D_SetOffset}; }
  Property<Vector2> size() const { return {m_EntityID, BoxCollider2D_GetSize, BoxCollider2D_SetSize}; }
  Property<float> rotation() const { return {m_EntityID, BoxCollider2D_GetRotation, BoxCollider2D_SetRotation}; }
  Property<float> density() const { return {m_EntityID, BoxCollider2D_GetDensity, BoxCollider2D_SetDensity}; }
  Property<float> friction() const { return {m_EntityID, BoxCollider2D_GetFriction, BoxCollider2D_SetFriction}; }
  Property<float> restitution() const { return {m_EntityID, BoxCollider2D_GetRestitution, BoxCollider2D_SetRestitution}; }
  Property<float> restitution_threshold() const { return {m_EntityID, BoxCollider2D_GetRestitutionThreshold, BoxCollider2D_SetRestitutionThreshold}; }
  static constexpr const char *TypeName = "BoxCollider2D";
  uint64_t GetEntityID() const { return m_EntityID; }
  // Every field as (name, value), for printing (see Core/Formatter.h).
  template <typename F> void ForEachField(F &&field) const {
    field("offset", offset());
    field("size", size());
    field("rotation", rotation());
    field("density", density());
    field("friction", friction());
    field("restitution", restitution());
    field("restitution_threshold", restitution_threshold());
  }

private:
  uint64_t m_EntityID = 0;
};

} // namespace CatEngine
