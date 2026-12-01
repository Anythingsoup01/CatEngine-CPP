#include "cepch.h" // IWYU pragma: keep

#include "Material.h"

#include "CatEngine/Core/Formatter.h"
#include "CatEngine/Project/Project.h"

#include <yaml-cpp/yaml.h>

namespace CatEngine {

bool Material::operator==(const Material &o) const {
  return Shader == o.Shader && BaseColor == o.BaseColor && BaseColorTexture == o.BaseColorTexture &&
         Roughness == o.Roughness && Metallic == o.Metallic && EmissionColor == o.EmissionColor &&
         EmissionStrength == o.EmissionStrength && Tiling == o.Tiling && Offset == o.Offset;
}

bool MaterialSerializer::Serialize(const std::filesystem::path &path, const Material &m) {
  CE_PROFILE_FUNCTION();
  YAML::Emitter out;
  out << YAML::BeginMap << YAML::Key << "Material" << YAML::Value << YAML::BeginMap;
  out << YAML::Key << "Shader" << YAML::Value << m.Shader;
  out << YAML::Key << "BaseColor" << YAML::Value << m.BaseColor;
  out << YAML::Key << "BaseColorTexture" << YAML::Value << m.BaseColorTexture;
  out << YAML::Key << "Roughness" << YAML::Value << m.Roughness;
  out << YAML::Key << "Metallic" << YAML::Value << m.Metallic;
  out << YAML::Key << "EmissionColor" << YAML::Value << m.EmissionColor;
  out << YAML::Key << "EmissionStrength" << YAML::Value << m.EmissionStrength;
  out << YAML::Key << "Tiling" << YAML::Value << m.Tiling;
  out << YAML::Key << "Offset" << YAML::Value << m.Offset;
  out << YAML::EndMap << YAML::EndMap;

  std::ofstream file(path, std::ios::binary);
  if (!file)
    return false;
  file << out.c_str();
  return (bool)file;
}

bool MaterialSerializer::Deserialize(const std::filesystem::path &path, Material &m) {
  CE_PROFILE_FUNCTION();
  YAML::Node root;
  try {
    root = YAML::LoadFile(path.string());
  } catch (const YAML::Exception &e) {
    CE_API_ERROR("Couldn't read material '{}': {}", path.generic_string(), e.what());
    return false;
  }
  const YAML::Node node = root["Material"];
  if (!node)
    return false;
  try { // (missing keys keep their defaults)
    const Material d;
    m.Shader = node["Shader"].as<UUID>(UUID(0));
    m.BaseColor = node["BaseColor"].as<glm::vec4>(d.BaseColor);
    m.BaseColorTexture = node["BaseColorTexture"].as<UUID>(UUID(0));
    m.Roughness = node["Roughness"].as<float>(d.Roughness);
    m.Metallic = node["Metallic"].as<float>(d.Metallic);
    m.EmissionColor = node["EmissionColor"].as<glm::vec3>(d.EmissionColor);
    m.EmissionStrength = node["EmissionStrength"].as<float>(d.EmissionStrength);
    m.Tiling = node["Tiling"].as<glm::vec2>(d.Tiling);
    m.Offset = node["Offset"].as<glm::vec2>(d.Offset);
  } catch (const YAML::Exception &e) {
    CE_API_ERROR("Material '{}' is malformed: {}", path.generic_string(), e.what());
    return false;
  }
  return true;
}

AssetHandle CreateNewMaterial(const std::filesystem::path &dir, const std::string &name) {
  CE_PROFILE_FUNCTION();
  std::filesystem::path path = dir / (name + ".catmaterial");
  for (int i = 1; std::filesystem::exists(path); ++i)
    path = dir / (name + "_" + std::to_string(i) + ".catmaterial");
  if (!MaterialSerializer::Serialize(path, Material()))
    return 0;
  return Project::GetActive()->GetEditorAssetManager()->ImportNewAsset(path);
}

} // namespace CatEngine
