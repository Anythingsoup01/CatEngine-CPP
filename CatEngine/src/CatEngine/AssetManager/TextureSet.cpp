#include "cepch.h" // IWYU pragma: keep

#include "TextureSet.h"

#include "CatEngine/AssetManager/AssetManager.h"
#include "CatEngine/Project/Project.h"
#include "CatEngine/Renderer/Material.h"

namespace CatEngine {

namespace {

constexpr const char *kSuffixes[] = {"_Normal", "_MetallicRoughness", "_Occlusion", "_Emission", "_Height"};
constexpr const char *kBaseSuffix = "_BaseColor";

bool EndsWith(const std::string &text, const std::string &end) {
  return text.size() > end.size() && text.compare(text.size() - end.size(), end.size(), end) == 0;
}

// Texture assets by their image's folder and name without extension ("Textures/Brick"), rebuilt
// when the registry changes size (or a second has passed: a rename keeps the size).
const std::unordered_map<std::string, AssetHandle> &Index() {
  static std::unordered_map<std::string, AssetHandle> s_Index;
  static size_t s_Count = ~size_t(0);
  static const void *s_Registry = nullptr;
  static std::chrono::steady_clock::time_point s_Built;
  auto am = Project::GetActive() ? Project::GetActive()->GetEditorAssetManager() : nullptr;
  if (!am) {
    s_Index.clear();
    return s_Index;
  }
  const auto &registry = am->GetAssetRegistry();
  const auto now = std::chrono::steady_clock::now();
  if (registry.size() != s_Count || &registry != s_Registry || now - s_Built > std::chrono::seconds(1)) {
    s_Index.clear();
    for (const auto &[handle, meta] : registry)
      if (meta.Type == AssetType::Texture2D) {
        std::filesystem::path key = meta.SourceFilePath;
        key.replace_extension();
        s_Index[key.generic_string()] = handle;
      }
    s_Count = registry.size();
    s_Registry = &registry;
    s_Built = now;
  }
  return s_Index;
}

// "Textures/Brick" for Brick.png and Brick_BaseColor.png.
std::string SetKey(AssetHandle texture) {
  auto am = Project::GetActive()->GetEditorAssetManager();
  if (!texture || !am->IsAssetHandleValid(texture) || am->GetAssetType(texture) != AssetType::Texture2D)
    return {};
  std::filesystem::path key = am->GetMetaData(texture).SourceFilePath;
  key.replace_extension();
  std::string out = key.generic_string();
  if (EndsWith(out, kBaseSuffix))
    out.resize(out.size() - std::strlen(kBaseSuffix));
  return out;
}

AssetHandle Lookup(const std::string &key) {
  const auto &index = Index();
  const auto it = index.find(key);
  return it == index.end() ? AssetHandle(0) : it->second;
}

} // namespace

std::vector<std::pair<const char *, AssetHandle>> TextureSet::Maps() const {
  std::vector<std::pair<const char *, AssetHandle>> out;
  for (const auto &[name, handle] : {std::pair{"Normal", Normal}, {"Metallic / Roughness", MetallicRoughness},
                                     {"Occlusion", Occlusion}, {"Emission", Emission}, {"Height", Height}})
    if (handle)
      out.push_back({name, handle});
  return out;
}

TextureSet TextureSet::Find(AssetHandle texture) {
  TextureSet set;
  const std::string key = SetKey(texture);
  if (key.empty())
    return set;
  set.BaseColor = texture;
  AssetHandle *slots[] = {&set.Normal, &set.MetallicRoughness, &set.Occlusion, &set.Emission, &set.Height};
  for (size_t i = 0; i < std::size(kSuffixes); ++i)
    if (const AssetHandle map = Lookup(key + kSuffixes[i]); map && map != texture)
      *slots[i] = map;
  return set;
}

AssetHandle TextureSet::BaseOf(AssetHandle texture) {
  auto am = Project::GetActive()->GetEditorAssetManager();
  if (!texture || !am->IsAssetHandleValid(texture) || am->GetAssetType(texture) != AssetType::Texture2D)
    return 0;
  std::filesystem::path path = am->GetMetaData(texture).SourceFilePath;
  path.replace_extension();
  const std::string name = path.generic_string();
  for (const char *suffix : kSuffixes)
    if (EndsWith(name, suffix)) {
      const std::string key = name.substr(0, name.size() - std::strlen(suffix));
      if (const AssetHandle base = Lookup(key))
        return base;
      if (const AssetHandle base = Lookup(key + kBaseSuffix))
        return base;
    }
  return 0;
}

void TextureSet::ApplyTo(Material &material, AssetHandle texture, AssetHandle previous) {
  const TextureSet set = Find(texture), old = Find(previous);
  material.BaseColorTexture = texture;
  auto take = [](AssetHandle &slot, AssetHandle map, AssetHandle oldMap) {
    if (map)
      slot = map;
    else if (slot && slot == oldMap)
      slot = 0; // (the old colour's map: it doesn't belong to this one)
  };
  const bool hadMetallicRoughness = material.MetallicRoughnessMap != 0;
  const bool hadEmission = material.EmissionMap != 0;
  take(material.NormalMap, set.Normal, old.Normal);
  take(material.MetallicRoughnessMap, set.MetallicRoughness, old.MetallicRoughness);
  take(material.OcclusionMap, set.Occlusion, old.Occlusion);
  take(material.EmissionMap, set.Emission, old.Emission);
  // A metallic / roughness map holds the values: the factors (which scale it) go to 1.
  if (set.MetallicRoughness && !hadMetallicRoughness)
    material.Roughness = material.Metallic = 1.0f;
  if (set.Emission && material.EmissionStrength <= 0.0f) {
    material.EmissionColor = glm::vec3(1.0f);
    material.EmissionStrength = 1.0f;
  } else if (hadEmission && !material.EmissionMap) {
    // With no map the emission glows everywhere (the map is white then): it was the map's.
    material.EmissionStrength = 0.0f;
  }
}

} // namespace CatEngine
