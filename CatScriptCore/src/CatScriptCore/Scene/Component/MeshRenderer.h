#pragma once

#include "CatScriptCore/InternalCalls/InternalCalls.h"
#include "CatScriptCore/Scene/Component/Property.h"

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

  static constexpr const char *TypeName = "MeshRenderer";
  uint64_t GetEntityID() const { return m_EntityID; }
  template <typename F> void ForEachField(F &&field) const {
    field("active", active());
    field("mesh", mesh());
  }

private:
  uint64_t m_EntityID = 0;
};

} // namespace CatEngine
