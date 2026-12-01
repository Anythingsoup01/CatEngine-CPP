#pragma once

#include "CatScriptCore/InternalCalls/InternalCalls.h"
#include "CatScriptCore/Scene/Component/Property.h"

#include <cstdint>

namespace CatEngine {

// Draws a circle or ring.
struct CircleRenderer {
  // Whether it belongs to an object (one from a missing component or field is empty).
  explicit operator bool() const { return m_EntityID != 0; }
public:
  CircleRenderer() = default;
  CircleRenderer(uint64_t entityID) : m_EntityID(entityID) {}

  Property<Vector4> color() const { return {m_EntityID, CircleRenderer_GetColor, CircleRenderer_SetColor}; }
  Property<float> thickness() const { return {m_EntityID, CircleRenderer_GetThickness, CircleRenderer_SetThickness}; }
  Property<float> fade() const { return {m_EntityID, CircleRenderer_GetFade, CircleRenderer_SetFade}; }
  static constexpr const char *TypeName = "CircleRenderer";
  uint64_t GetEntityID() const { return m_EntityID; }
  // Every field as (name, value), for printing (see Core/Formatter.h).
  template <typename F> void ForEachField(F &&field) const {
    field("color", color());
    field("thickness", thickness());
    field("fade", fade());
  }

private:
  uint64_t m_EntityID = 0;
};

} // namespace CatEngine
