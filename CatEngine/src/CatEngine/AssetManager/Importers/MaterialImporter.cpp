#include "cepch.h" // IWYU pragma: keep

#include "MaterialImporter.h"

#include "CatEngine/Project/Project.h"

namespace CatEngine {

Ref<Material> MaterialImporter::ImportMaterial(AssetHandle handle, Asset::MetaData &metaData) {
  CE_PROFILE_FUNCTION();
  return ConstImportMaterial(handle, metaData);
}

Ref<Material> MaterialImporter::ConstImportMaterial(AssetHandle handle, const Asset::MetaData &metaData) {
  CE_PROFILE_FUNCTION();
  Ref<Material> material = CreateRef<Material>();
  const std::filesystem::path path = Project::GetAssetDirectory() / metaData.SourceFilePath;
  if (!MaterialSerializer::Deserialize(path, *material))
    return nullptr;
  material->SetAssetHandle(handle);
  return material;
}

} // namespace CatEngine
