#pragma once

#include "CatEngine/AssetManager/Asset.h"

#include <vector>

namespace CatEngine {

// Draws a mesh (an imported Mesh asset, or a built-in primitive: MeshLibrary) at the entity's
// transform, lit by the scene's lights, with a Material per submesh.
struct MeshRendererComponent {
  bool Active = true;
  AssetHandle Mesh = 0;                // MeshLibrary::Get(Mesh)
  std::vector<AssetHandle> Materials;  // per submesh; 0 or missing: the mesh's own (imported)

  bool RuntimeDirty = false;
  bool EditDirty = false;
  bool PrefabDirty = false;

  MeshRendererComponent() = default;
  MeshRendererComponent(const MeshRendererComponent &) = default;
  explicit MeshRendererComponent(AssetHandle mesh) : Mesh(mesh) {}
};

} // namespace CatEngine
