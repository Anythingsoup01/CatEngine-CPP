#pragma once

#include "CatEngine/Renderer/Mesh.h"

#include <glm/glm.hpp>
#include <set>

namespace CatEngine {

// ---------------------------------------------------------------------------------------------
// PolyMesh: a mesh as it's modelled. Shared vertices, faces of any number of corners (quads,
// n-gons), a UV per face corner, a material slot per face. Mesh is what's drawn; PolyMesh is
// what the Mesh Editor edits and what a .catmesh file holds.
//
// - ToMesh(): triangles to draw, with normals smoothed across edges flatter than SmoothAngle
//   (so a cube's faces stay flat and a sphere is smooth).
// - FromMesh(): back from triangles (an imported model, a primitive): vertices at the same spot
//   welded, and flat triangle pairs joined into quads.
// ---------------------------------------------------------------------------------------------
struct PolyCorner {
  uint32_t Vertex = 0;
  glm::vec2 UV{0.0f};
};

struct PolyFace {
  std::vector<PolyCorner> Corners; // counter-clockwise seen from the front
  uint32_t Material = 0;           // a slot in PolyMesh::Materials
};

struct PolyMesh;
// Writes a new <name>.catmesh into `dir` (a copy of a primitive, to model from) and imports it.
AssetHandle CreateNewMesh(const std::filesystem::path &dir, const std::string &name, MeshPrimitive from);

struct PolyMesh {
  std::vector<glm::vec3> Positions;
  std::vector<PolyFace> Faces;
  std::vector<MeshMaterial> Materials{MeshMaterial{"Default"}};
  float SmoothAngle = 30.0f; // degrees: edges flatter than this are shaded smooth
  // UV seams: edges (vertex pairs, smaller first) that UV unwrapping cuts along.
  std::set<std::pair<uint32_t, uint32_t>> Seams;
  static std::pair<uint32_t, uint32_t> EdgeKey(uint32_t a, uint32_t b) { return a < b ? std::pair{a, b} : std::pair{b, a}; }

  static PolyMesh FromMesh(const Mesh &mesh);
  Ref<Mesh> ToMesh() const;
  // Triangles, normals and submeshes for drawing (what ToMesh wraps in a Mesh).
  void Build(std::vector<MeshVertex> &vertices, std::vector<uint32_t> &indices, std::vector<SubMesh> &submeshes) const;

  glm::vec3 FaceNormal(const PolyFace &face) const; // unit length (Newell's method)
  // Every face corner's shading normal, face by face (smooth within SmoothAngle, else flat).
  std::vector<glm::vec3> CornerNormals() const;
  glm::vec3 FaceCenter(const PolyFace &face) const;
  // Vertices no face uses are dropped, and faces with fewer than 3 distinct corners. Returns
  // where each old vertex went (-1: dropped).
  std::vector<int64_t> RemoveUnused();

  // .catmesh (YAML): positions, faces with their UVs, seams, material slots (name, colour, surface).
  bool Save(const std::filesystem::path &path) const;
  static bool Load(const std::filesystem::path &path, PolyMesh &out);
};

} // namespace CatEngine
