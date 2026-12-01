#include "cepch.h" // IWYU pragma: keep
#include "PrefabImporter.h"

#include "CatEngine/Project/Project.h"
#include "CatEngine/Prefab/PrefabSerializer.h"

namespace CatEngine {

Ref<Prefab> PrefabImporter::ImportPrefab(AssetHandle handle, Asset::MetaData &metaData) {
  CE_PROFILE_FUNCTION();
  return LoadPrefab(handle, Project::GetAssetDirectory() / metaData.SourceFilePath);
}
Ref<Prefab> PrefabImporter::ConstImportPrefab(AssetHandle handle, const Asset::MetaData &metaData) {
  CE_PROFILE_FUNCTION();
  return LoadPrefab(handle, Project::GetAssetDirectory() / metaData.SourceFilePath);
}
Ref<Prefab> PrefabImporter::LoadPrefab(const AssetHandle &handle, const std::filesystem::path &filePath) {
  CE_PROFILE_FUNCTION();
  Ref<Prefab> prefab = CreateRef<Prefab>();
  PrefabSerializer::Deserialize(filePath, prefab);

  return prefab;
}

} // namespace CatEngine
