#include "cepch.h" // IWYU pragma: keep

#include "AssetImporter.h"

#include "AssetTypeInfo.h"

namespace CatEngine {

Ref<Asset> AssetImporter::ImportAsset(const AssetHandle &handle, Asset::MetaData& metaData) {
  CE_PROFILE_FUNCTION();
  const AssetTypeInfo *t = AssetTypes::Get(metaData.Type);
  if (!t) {
    CE_API_ERROR("No importer available for AssetType: {}", (uint16_t)metaData.Type);
    return nullptr;
  }
  return t->Import(handle, metaData);
}

Ref<Asset> AssetImporter::ImportAsset(const AssetHandle &handle, const Asset::MetaData& metaData) {
  CE_PROFILE_FUNCTION();
  const AssetTypeInfo *t = AssetTypes::Get(metaData.Type);
  if (!t) {
    CE_API_ERROR("No importer available for AssetType: {}", (uint16_t)metaData.Type);
    return nullptr;
  }
  return t->ConstImport(handle, metaData);
}

}
