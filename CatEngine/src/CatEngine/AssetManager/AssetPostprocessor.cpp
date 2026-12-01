#include "cepch.h" // IWYU pragma: keep

#include "AssetPostprocessor.h"

#include "CatEngine/Core/Hash.h"
#include "CatEngine/Project/Project.h"

namespace CatEngine {

void AssetPostprocessor::OnFileModified(const std::filesystem::path &filePath) {
  CE_PROFILE_FUNCTION();
  if (filePath.extension() == ".catprefab") {
    ReloadPrefabAsset(filePath);
  }
  if (filePath.extension() == ".catscene") {
    ReloadSceneAsset(filePath);
  }
}

void AssetPostprocessor::ReloadPrefabAsset(const std::filesystem::path &filePath) {
  CE_PROFILE_FUNCTION();
  auto assetManager = Project::GetActive()->GetEditorAssetManager();
  std::filesystem::path assetPath = filePath;
  assetPath.replace_extension(".catprefabasset");
  uint32_t pathHash = Hash::GenerateFNVHash(assetPath.generic_string());
  UUID prefabID = assetManager->GetAssetHandle(pathHash);
  if (prefabID == 0)
    return;

  if (!assetManager->ReloadAssetFromDisk(assetPath))
    return;
}

void AssetPostprocessor::ReloadSceneAsset(const std::filesystem::path &filePath) {
  CE_PROFILE_FUNCTION();
  auto assetManager = Project::GetActive()->GetEditorAssetManager();
  std::filesystem::path assetPath = filePath;
  assetPath.replace_extension(".catsceneasset");
  uint32_t pathHash = Hash::GenerateFNVHash(assetPath.generic_string());
  UUID prefabID = assetManager->GetAssetHandle(pathHash);
  if (prefabID == 0)
    return;

  if (!assetManager->ReloadAssetFromDisk(assetPath))
    return;
}

} // namespace CatEngine
