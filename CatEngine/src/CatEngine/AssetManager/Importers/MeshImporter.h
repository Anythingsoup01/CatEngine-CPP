#pragma once

#include "CatEngine/AssetManager/Asset.h"
#include "CatEngine/Renderer/Mesh.h"

namespace CatEngine {

// ---------------------------------------------------------------------------------------------
// Meshes from model files: one Mesh per file, every node's geometry placed where the file puts
// it, one submesh per material.
//
//   .gltf / .glb   glTF 2.0 (Blender: File > Export > glTF 2.0): normals, UVs, materials' base
//                  colour and texture (embedded or beside the file)
//   .obj           Wavefront OBJ, with its .mtl's diffuse colour and texture
//   .catmesh       made in the Mesh Editor (PolyMesh)
//   .blend         converted to a .glb by Blender itself, run in the background (cached in
//                  Assets/.cache/Blender, redone when the .blend changes). Needs Blender:
//                  on PATH, as the flatpak, or at $CE_BLENDER.
// ---------------------------------------------------------------------------------------------
class MeshImporter {
public:
  static Ref<Mesh> ImportMesh(AssetHandle handle, Asset::MetaData &metaData);
  static Ref<Mesh> ConstImportMesh(AssetHandle handle, const Asset::MetaData &metaData);

  // From any supported file (an absolute path). Reasons for failing go to `error`.
  static Ref<Mesh> LoadFile(const std::filesystem::path &path, std::string *error = nullptr);

  // The Blender this machine has (empty if none), and how to run it.
  static std::vector<std::string> FindBlender();
};

} // namespace CatEngine
