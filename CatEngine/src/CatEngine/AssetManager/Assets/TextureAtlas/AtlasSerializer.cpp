#include "cepch.h" // IWYU pragma: keep
#include "AtlasSerializer.h"

#include "CatEngine/Core/Formatter.h"

#include <yaml-cpp/yaml.h>

namespace CatEngine {

bool AtlasSerializer::Serialize(const std::filesystem::path &path, const Ref<TextureAtlas> &a, const AssetHandle &textureHandle) {
  CE_PROFILE_FUNCTION();
  YAML::Emitter out;
  out << YAML::BeginMap;
  out << YAML::Key << "TextureAtlas" << YAML::Value << YAML::BeginMap;

  out << YAML::Key << "Version" << YAML::Value << 1;
  out << YAML::Key << "Texture" << YAML::Value << (textureHandle ? textureHandle : a->GetTexture());
  // Cached so the atlas still has valid UVs if its texture asset is loaded later.
  out << YAML::Key << "TextureWidth" << YAML::Value << a->GetTextureSize().x;
  out << YAML::Key << "TextureHeight" << YAML::Value << a->GetTextureSize().y;
  out << YAML::Key << "HalfTexelInset" << YAML::Value << a->GetHalfTexelInset();

  out << YAML::Key << "Regions" << YAML::Value << YAML::BeginSeq;
  for (const AtlasRegion &r : a->GetRegions()) {
    out << YAML::BeginMap;
    out << YAML::Key << "Name" << YAML::Value << r.Name;
    out << YAML::Key << "X" << YAML::Value << r.Pos.x;
    out << YAML::Key << "Y" << YAML::Value << r.Pos.y;
    out << YAML::Key << "W" << YAML::Value << r.Size.x;
    out << YAML::Key << "H" << YAML::Value << r.Size.y;
    out << YAML::Key << "Pivot" << YAML::Value << r.Pivot;
    out << YAML::Key << "BorderL" << YAML::Value << r.Border.x;
    out << YAML::Key << "BorderT" << YAML::Value << r.Border.y;
    out << YAML::Key << "BorderR" << YAML::Value << r.Border.z;
    out << YAML::Key << "BorderB" << YAML::Value << r.Border.w;
    out << YAML::EndMap;
  }
  out << YAML::EndSeq;

  out << YAML::EndMap << YAML::EndMap;

  std::ofstream fout(path);
  if (!fout)
    return false;
  fout << out.c_str();
  return fout.good();
}

bool AtlasSerializer::Deserialize(const std::filesystem::path &path, Ref<TextureAtlas> a) {
  CE_PROFILE_FUNCTION();
  YAML::Node data;
  try {
    data = YAML::LoadFile(path.string());
  } catch (const YAML::Exception &e) { // covers ParserException and BadFile
    CE_API_ERROR("Failed to load texture atlas '{0}': {1}", path.string(), e.what());
    return false;
  }

  YAML::Node root = data["TextureAtlas"];
  if (!root) {
    CE_API_ERROR("'{0}' is not a texture atlas file.", path.string());
    return false;
  }

  a->ClearRegions();

  if (root["Texture"])
    a->SetTexture(root["Texture"].as<AssetHandle>());
  if (!a->HasValidTexture()) // texture not loadable (yet): fall back to the saved size
    a->SetTextureSize({root["TextureWidth"].as<int>(0), root["TextureHeight"].as<int>(0)});
  a->SetHalfTexelInset(root["HalfTexelInset"].as<bool>(true));

  int rejected = 0;
  if (YAML::Node regions = root["Regions"]) {
    for (const auto &n : regions) {
      AtlasRegion r;
      r.Name = n["Name"].as<std::string>("Region");
      r.Pos = {n["X"].as<int>(0), n["Y"].as<int>(0)};
      r.Size = {n["W"].as<int>(0), n["H"].as<int>(0)};
      r.Pivot = n["Pivot"].as<glm::vec2>(glm::vec2{0.5f});
      r.Border = {n["BorderL"].as<int>(0), n["BorderT"].as<int>(0),
                  n["BorderR"].as<int>(0), n["BorderB"].as<int>(0)};
      if (a->AddRegion(std::move(r)) == TextureAtlas::kInvalidIndex)
        ++rejected;
    }
  }

  if (rejected > 0)
    CE_API_WARN("Atlas '{0}': {1} invalid region(s) were skipped.", path.string(), rejected);
  return true;
}

} // namespace CatEngine
