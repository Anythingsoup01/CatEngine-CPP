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
  // The mesh's level of detail drawn: 0 the mesh itself, each one after about half the
  // triangles (Mesh: built in the background when first asked for; the nearest built so far is
  // drawn). Games choose it, by distance say.
  uint32_t Lod = 0;
  bool CastShadows = true;
  // Left out of drawing this frame by a game's own culling (what it decides can't be seen): unlike
  // Active, it isn't saved, and doesn't stand for the game's own on / off.
  bool Culled = false;

  bool RuntimeDirty = false;
  bool EditDirty = false;
  bool PrefabDirty = false;

  MeshRendererComponent() = default;
  MeshRendererComponent(const MeshRendererComponent &) = default;
  explicit MeshRendererComponent(AssetHandle mesh) : Mesh(mesh) {}
};

} // namespace CatEngine
