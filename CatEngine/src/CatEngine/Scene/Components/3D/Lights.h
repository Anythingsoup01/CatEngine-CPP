#pragma once

#include <glm/glm.hpp>

namespace CatEngine {

// Light shining one way everywhere (the sun), along the entity's forward (-Z) direction; turn
// the entity to aim it. One per scene is used (the first active one). Its Ambient lights
// everything a little, so shadowed sides aren't black. It casts shadows (lit meshes onto lit
// meshes) unless Cast Shadows is off.
struct DirectionalLightComponent {
  bool Active = true;
  glm::vec3 Color{1.0f};
  float Intensity = 1.0f;
  glm::vec3 AmbientColor{0.18f, 0.19f, 0.22f};
  bool CastShadows = true;
  float ShadowStrength = 1.0f; // 0: none .. 1: only the ambient light in shadow

  bool RuntimeDirty = false;
  bool EditDirty = false;
  bool PrefabDirty = false;

  DirectionalLightComponent() = default;
  DirectionalLightComponent(const DirectionalLightComponent &) = default;
};

// Light from the entity's position in every direction, fading out by Range. Up to 16 per scene.
struct PointLightComponent {
  bool Active = true;
  glm::vec3 Color{1.0f};
  float Intensity = 8.0f;
  float Range = 10.0f;

  bool RuntimeDirty = false;
  bool EditDirty = false;
  bool PrefabDirty = false;

  PointLightComponent() = default;
  PointLightComponent(const PointLightComponent &) = default;
};

} // namespace CatEngine
