#pragma once

#include "CatEngine/AssetManager/Asset.h"

#include <yaml-cpp/yaml.h>

namespace CatEngine {

struct AssetTypeInfo {
  AssetType Type = AssetType::None;
  std::string Name;                          // serialized in the asset file, e.g. "TextureAtlas"
  std::string AssetExtension;                // the metadata file, e.g. ".cattextureatlasasset"
  std::vector<std::string> SourceExtensions; // raw files this type imports, e.g. ".png"

  // true: the editor creates and edits the source, so deleting the asset deletes the source too.
  // false: the source is the user's file (a .png, a .ttf) and is left alone.
  bool EditorOwnsSource = false;

  // Required
  std::function<Ref<Asset>(AssetHandle, Asset::MetaData &)> Import;
  std::function<Ref<Asset>(AssetHandle, const Asset::MetaData &)> ConstImport;

  // Optional. Null Save means the source is read-only (fonts, textures).
  std::function<bool(const Ref<Asset> &, const std::filesystem::path &)> Save;

  // Optional type-specific metadata fields, written after the common ones.
  std::function<void(YAML::Emitter &, const Asset::MetaData &)> WriteMeta;
  std::function<void(const YAML::Node &, Asset::MetaData &)> ReadMeta;

  // Optional. The assets this one is built from, read from metadata so nothing needs loading.
  std::function<void(const Asset::MetaData &, std::vector<AssetHandle> &)> Dependencies;
};

class AssetTypes {
public:
  // Returns false (and logs) if the info is invalid or collides with a registered type,
  // name or extension. Nothing is registered in that case.
  static bool Register(AssetTypeInfo info);

  // Registers every built-in type. Safe to call more than once.
  static void RegisterBuiltins();

  static const AssetTypeInfo *Get(AssetType type);
  static const AssetTypeInfo *FindByName(std::string_view name);
  static const AssetTypeInfo *FindBySourceExtension(std::string_view ext);
  static const AssetTypeInfo *FindByAssetExtension(std::string_view ext);

  static bool IsAssetExtension(std::string_view ext) { return FindByAssetExtension(ext) != nullptr; }
  static bool IsSourceExtension(std::string_view ext) { return FindBySourceExtension(ext) != nullptr; }

  // Replaces AssetTypeToString / StringToAssetType.
  static std::string ToString(AssetType type);
  static AssetType FromString(std::string_view name);

  static const std::vector<std::unique_ptr<AssetTypeInfo>> &All();

  // Lowercases and guarantees a leading dot. "PNG" and ".Png" both become ".png".
  static std::string NormalizeExtension(std::string_view ext);
private:
  static inline std::vector<Scope<AssetTypeInfo>> s_Storage;
};

} // namespace CatEngine
