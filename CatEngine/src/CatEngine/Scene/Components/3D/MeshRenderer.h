#pragma once

#include "CatEngine/AssetManager/Asset.h"

#include <glm/glm.hpp>

namespace CatEngine {

// Draws a mesh (an imported Mesh asset, or a built-in primitive: MeshLibrary) at the entity's
// transform, lit by the scene's lights.
struct MeshRendererComponent {
  bool Active = true;
  AssetHandle Mesh = 0;      // MeshLibrary::Get(Mesh)
  glm::vec4 Color{1.0f};     // multiplies the mesh's own material colour
  AssetHandle Texture = 0;   // replaces the mesh's own base colour texture (0: keep it)
  float TilingFactor = 1.0f;
  bool OverrideSurface = false; // use the two below instead of the mesh material's
  float Roughness = 0.6f;
  float Metallic = 0.0f;

  bool RuntimeDirty = false;
  bool EditDirty = false;
  bool PrefabDirty = false;

  MeshRendererComponent() = default;
  MeshRendererComponent(const MeshRendererComponent &) = default;
  explicit MeshRendererComponent(AssetHandle mesh) : Mesh(mesh) {}
};

} // namespace CatEngine
