#pragma once

#include "CatScriptCore/InternalCalls/InternalCalls.h"
#include "CatScriptCore/Scene/Component/Property.h"
#include "CatScriptCore/Types/Vector.h"

#include <cstdint>

namespace CatEngine {

// Draws a mesh with a material per submesh (API 19). Meshes and materials are asset IDs (as
// the Inspector shows them; a built-in primitive's too). Changing one changes this object only.
struct MeshRenderer {
  explicit operator bool() const { return m_EntityID != 0; }

public:
  MeshRenderer() = default;
  MeshRenderer(uint64_t entityID) : m_EntityID(entityID) {}

  Property<bool> active() const { return {m_EntityID, MeshRenderer_GetActive, MeshRenderer_SetActive}; }
  Property<uint64_t> mesh() const { return {m_EntityID, MeshRenderer_GetMesh, MeshRenderer_SetMesh}; }
  // The material on a submesh (0: the mesh's own); setting one past the end adds slots.
  uint64_t GetMaterial(int32_t submesh = 0) const { return m_EntityID ? MeshRenderer_GetMaterial(m_EntityID, submesh) : 0; }
  void SetMaterial(uint64_t material, int32_t submesh = 0) {
    if (m_EntityID)
      MeshRenderer_SetMaterial(m_EntityID, submesh, material);
  }
  int32_t GetMaterialCount() const { return m_EntityID ? MeshRenderer_GetMaterialCount(m_EntityID) : 0; }

  // ---- Drawing less (API 23): what a game's own culling and level-of-detail choices set ----
  // The mesh's level of detail drawn: 0 the mesh itself, each level after about half the
  // triangles. The levels are built in the background the first time any is asked for; until
  // then (and past the last) the nearest built one is drawn.
  Property<int32_t> lod() const { return {m_EntityID, MeshRenderer_GetLod, MeshRenderer_SetLod}; }
  // The levels ready so far (1: only the mesh itself). Asking starts building them.
  int32_t GetLodCount() const { return m_EntityID && MeshRenderer_GetLodCount ? MeshRenderer_GetLodCount(m_EntityID) : 0; }
  Property<bool> castShadows() const { return {m_EntityID, MeshRenderer_GetCastShadows, MeshRenderer_SetCastShadows}; }
  // Left out of drawing (and shadows) because the game decided it can't be seen: unlike active(),
  // it isn't saved and isn't the game's own on / off, so culling never fights other code.
  Property<bool> culled() const { return {m_EntityID, MeshRenderer_GetCulled, MeshRenderer_SetCulled}; }
  // The world-space box around its mesh, as placed now. False without a mesh.
  bool GetBounds(Vector3 &min, Vector3 &max) const {
    return m_EntityID && MeshRenderer_GetBounds && MeshRenderer_GetBounds(m_EntityID, &min, &max);
  }

  static constexpr const char *TypeName = "MeshRenderer";
  uint64_t GetEntityID() const { return m_EntityID; }
  template <typename F> void ForEachField(F &&field) const {
    field("active", active());
    field("mesh", mesh());
    field("lod", lod());
    field("castShadows", castShadows());
    field("culled", culled());
  }

private:
  uint64_t m_EntityID = 0;
};

} // namespace CatEngine
