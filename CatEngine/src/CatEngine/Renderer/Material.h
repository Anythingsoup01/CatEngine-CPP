#pragma once

#include "CatEngine/AssetManager/Asset.h"

#include <glm/glm.hpp>

namespace CatEngine {

// ---------------------------------------------------------------------------------------------
// Material (.catmaterial): how a mesh's surface looks. A Mesh Renderer has one per submesh.
//
// - Shader: a Lit Mesh or Unlit Mesh shader asset (Shader Editor), or none for the built-in lit
//   shader. A custom shader reads BaseColor as IN.Color and the texture through
//   SampleMainTexture(); the rest feeds the engine's lighting.
// - Edited in the Inspector (select it in the Assets panel); changes show at once and are saved
//   to the .catmaterial.
// ---------------------------------------------------------------------------------------------
class Material : public Asset {
public:
  static AssetType GetStaticType() { return AssetType::Material; }
  AssetType GetType() const override { return GetStaticType(); }

  AssetHandle Shader = 0; // a mesh ShaderAsset; 0: built-in lit
  glm::vec4 BaseColor{1.0f};
  AssetHandle BaseColorTexture = 0;
  float Roughness = 0.5f;
  float Metallic = 0.0f;
  glm::vec3 EmissionColor{1.0f};
  float EmissionStrength = 0.0f; // 0: no emission
  glm::vec2 Tiling{1.0f};
  glm::vec2 Offset{0.0f};

  bool operator==(const Material &other) const;
};

class MaterialSerializer {
public:
  static bool Serialize(const std::filesystem::path &path, const Material &material);
  static bool Deserialize(const std::filesystem::path &path, Material &material);
};

// Writes a new <name>.catmaterial (white, built-in lit) into `dir` and imports it.
AssetHandle CreateNewMaterial(const std::filesystem::path &dir, const std::string &name);

} // namespace CatEngine
