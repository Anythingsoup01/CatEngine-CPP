#pragma once

#include "CatEngine/AssetManager/Asset.h"
#include "CatEngine/Renderer/Texture.h"
#include "CatEngine/Renderer/VertexArray.h"

#include <glm/glm.hpp>

#include <atomic>

namespace CatEngine {

// ---------------------------------------------------------------------------------------------
// Mesh: triangles with normals and UVs, split into submeshes that each use one material.
//
// - Imported from .gltf / .glb (Blender's own export), .obj, or .blend (converted by Blender,
//   see MeshImporter), or built in code (the primitives below).
// - Kept on the CPU (the mesh editor edits it) and uploaded to the GPU when first drawn, or
//   again after MarkDirty().
// - Levels of detail: simplified copies of its triangles (about half as many each level), for
//   drawing it far away. Built on a worker thread the first time they're asked for
//   (GetLodCount); until then, and for meshes too small to simplify, there's only level 0. Each
//   piece of a surface keeps its open edges where they are, so pieces of one surface (a
//   terrain's tiles) still meet whatever level each is drawn at.
// - Built-in primitives have fixed handles, so they work in a game too (no asset file):
//   MeshLibrary::Get(handle) gives any mesh, built-in or asset.
// ---------------------------------------------------------------------------------------------

struct MeshVertex {
  glm::vec3 Position{0.0f};
  glm::vec3 Normal{0.0f, 1.0f, 0.0f};
  glm::vec2 TexCoord{0.0f}; // V up, like the engine's textures
};

// What a submesh looks like when the renderer doesn't override it (imported from the file).
struct MeshMaterial {
  std::string Name;
  glm::vec4 BaseColor{1.0f};
  Ref<Texture2D> BaseColorTexture; // owned by the mesh (embedded in a .glb, or beside the file)
  float Roughness = 0.6f;
  float Metallic = 0.0f;
  // The rest of glTF's maps (see Material for what each holds).
  Ref<Texture2D> NormalTexture;
  float NormalScale = 1.0f;
  Ref<Texture2D> MetallicRoughnessTexture;
  Ref<Texture2D> OcclusionTexture;
  float OcclusionStrength = 1.0f;
  Ref<Texture2D> EmissiveTexture;
  glm::vec3 Emissive{0.0f};
};

struct SubMesh {
  std::string Name;
  uint32_t IndexOffset = 0; // into the mesh's indices
  uint32_t IndexCount = 0;
  uint32_t MaterialIndex = 0;
};

class Mesh : public Asset {
public:
  static constexpr uint32_t kMaxLods = 4; // level 0 (the mesh itself) and up to three simplified

  Mesh() = default;
  Mesh(std::vector<MeshVertex> vertices, std::vector<uint32_t> indices, std::vector<SubMesh> submeshes = {},
       std::vector<MeshMaterial> materials = {});

  AssetType GetType() const override { return AssetType::Mesh; }

  const std::vector<MeshVertex> &GetVertices() const { return m_Vertices; }
  const std::vector<uint32_t> &GetIndices() const { return m_Indices; }
  const std::vector<SubMesh> &GetSubMeshes() const { return m_SubMeshes; }
  const std::vector<MeshMaterial> &GetMaterials() const { return m_Materials; }
  std::vector<MeshVertex> &EditVertices() { return m_Vertices; } // MarkDirty() after editing
  std::vector<uint32_t> &EditIndices() { return m_Indices; }

  // Bounds in the mesh's own space.
  const glm::vec3 &GetBoundsMin() const { return m_BoundsMin; }
  const glm::vec3 &GetBoundsMax() const { return m_BoundsMax; }
  uint32_t GetTriangleCount() const { return (uint32_t)m_Indices.size() / 3; }

  // The vertices or indices changed: bounds again, and a new upload when next drawn.
  void MarkDirty();
  // Everything replaced (the Mesh Editor's edits, shown live wherever the mesh is used).
  void Assign(std::vector<MeshVertex> vertices, std::vector<uint32_t> indices, std::vector<SubMesh> submeshes,
              std::vector<MeshMaterial> materials);
  // Smooth normals from the triangles (for files without them).
  void ComputeNormals();

  // One vertex array per submesh (they share the vertex buffer), uploading first if needed;
  // `lod`: that level's (the most detailed built so far, if it isn't yet).
  const Ref<VertexArray> &GetVertexArray(uint32_t submesh, uint32_t lod = 0);
  // The levels of detail ready (1: only the mesh itself). The first call starts building them.
  uint32_t GetLodCount();

private:
  void Upload();
  void ComputeBounds();
  void DropLods();

  // Levels 1.. as they're built: per level, per submesh, its triangles' indices.
  using LodIndices = std::vector<std::vector<std::vector<uint32_t>>>;
  struct LodBuild {
    std::atomic<bool> Done = false;
    LodIndices Levels;
  };

private:
  std::vector<MeshVertex> m_Vertices;
  std::vector<uint32_t> m_Indices;
  std::vector<SubMesh> m_SubMeshes;
  std::vector<MeshMaterial> m_Materials;
  glm::vec3 m_BoundsMin{0.0f}, m_BoundsMax{0.0f};

  bool m_Uploaded = false;
  Ref<VertexBuffer> m_VertexBuffer;
  std::vector<Ref<VertexArray>> m_VertexArrays;
  Ref<LodBuild> m_LodBuild; // (being built; the worker holds it too)
  bool m_LodsBuilt = false;
  LodIndices m_Lods;
  std::vector<std::vector<Ref<VertexArray>>> m_LodArrays; // (per level 1.., per submesh; made when drawn)
};

// The built-in shapes, and the one place meshes are looked up by handle.
enum class MeshPrimitive : uint8_t { None = 0, Cube, Sphere, Plane, Cylinder, Cone, Count };

class MeshLibrary {
public:
  // Built-in or asset (nullptr if it's neither, or the asset can't load).
  static Ref<Mesh> Get(AssetHandle handle);

  static AssetHandle GetPrimitiveHandle(MeshPrimitive primitive);
  static MeshPrimitive GetPrimitive(AssetHandle handle); // None for anything else
  static bool IsPrimitive(AssetHandle handle) { return GetPrimitive(handle) != MeshPrimitive::None; }
  static const char *GetPrimitiveName(MeshPrimitive primitive);

  // Unit-sized, centred on the origin (the plane lies on XZ, facing +Y).
  static Ref<Mesh> CreateCube();
  static Ref<Mesh> CreateSphere(uint32_t segments = 32, uint32_t rings = 16);
  static Ref<Mesh> CreatePlane(uint32_t subdivisions = 1);
  static Ref<Mesh> CreateCylinder(uint32_t segments = 32);
  static Ref<Mesh> CreateCone(uint32_t segments = 32);

  static void Shutdown(); // drops the built-in meshes' GPU buffers (before the renderer goes)
};

} // namespace CatEngine
