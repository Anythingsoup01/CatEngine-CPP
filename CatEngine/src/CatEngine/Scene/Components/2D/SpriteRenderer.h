#pragma once

#include "CatEngine/AssetManager/Asset.h"

#include <glm/glm.hpp>

namespace CatEngine {

struct SpriteRendererComponent {
  bool Active = true;
  glm::vec4 Color{1.f, 1.f, 1.f, 1.f};
  AssetHandle Texture = 0;
  AssetHandle Atlas = 0;
  std::string AtlasRegion = "";
  float TilingFactor = 1.0f;
  AssetHandle Shader = 0; // a ShaderAsset (custom sprite shader); 0 = the built-in one

  bool RuntimeDirty = false;
  bool EditDirty = false;
  bool PrefabDirty = false;

  SpriteRendererComponent() = default;
  SpriteRendererComponent(const SpriteRendererComponent &) = default;
  SpriteRendererComponent(const glm::vec4 &color, AssetHandle texture)
      : Color(color), Texture(texture) {}

  ~SpriteRendererComponent() = default;
};
} // namespace CatEngine
