#include "cepch.h" // IWYU pragma: keep

#include "AssetImporter.h"

#include "Importers/TextureImporter.h"
#include "Importers/AtlasImporter.h"
#include "Importers/SceneImporter.h"
#include "Importers/PrefabImporter.h"

namespace CatEngine {

using AssetImportFunction = std::function<Ref<Asset>(AssetHandle, Asset::MetaData&)>;
using ConstAssetImportFunction = std::function<Ref<Asset>(AssetHandle, const Asset::MetaData&)>;


static std::unordered_map<AssetType, AssetImportFunction> s_AssetImportFunctions = {
  { AssetType::Prefab, PrefabImporter::ImportPrefab },
  { AssetType::Texture2D, TextureImporter::ImportTexture2D },
  { AssetType::TextureAtlas, AtlasImporter::ImportAtlas },
  { AssetType::Scene, SceneImporter::ImportScene }
};

static std::unordered_map<AssetType, ConstAssetImportFunction> s_ConstAssetImportFunctions = {
  { AssetType::Prefab, PrefabImporter::ConstImportPrefab },
  { AssetType::Texture2D, TextureImporter::ConstImportTexture2D },
  { AssetType::TextureAtlas, AtlasImporter::ConstImportAtlas },
  { AssetType::Scene, SceneImporter::ConstImportScene }
};

Ref<Asset> AssetImporter::ImportAsset(const AssetHandle &handle, Asset::MetaData& metaData) {
  if (!s_AssetImportFunctions.contains(metaData.Type)) {
    CE_API_ERROR("No importer avaliable for AssetType: {}", (uint16_t)metaData.Type);
    return nullptr;
  }
  return s_AssetImportFunctions.at(metaData.Type)(handle, metaData);
}

Ref<Asset> AssetImporter::ImportAsset(const AssetHandle &handle, const Asset::MetaData& metaData) {
  if (!s_AssetImportFunctions.contains(metaData.Type)) {
    CE_API_ERROR("No importer avaliable for AssetType: {}", (uint16_t)metaData.Type);
    return nullptr;
  }
  return s_ConstAssetImportFunctions.at(metaData.Type)(handle, metaData);
}

}
