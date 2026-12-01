#include "cepch.h" // IWYU pragma: keep
#include "ShaderImporter.h"

#include "CatEngine/Project/Project.h"

namespace CatEngine {

Ref<ShaderAsset> ShaderImporter::ImportShader(AssetHandle handle, Asset::MetaData &metaData) {
  CE_PROFILE_FUNCTION();
  return ConstImportShader(handle, metaData);
}

Ref<ShaderAsset> ShaderImporter::ConstImportShader(AssetHandle handle, const Asset::MetaData &metaData) {
  CE_PROFILE_FUNCTION();
  const std::filesystem::path path = Project::GetAssetDirectory() / metaData.SourceFilePath;

  Ref<ShaderAsset> shader = CreateRef<ShaderAsset>();
  // Null (not a default shader) on a bad read, so it can never be saved over the real file.
  if (!ShaderSerializer::Deserialize(path, *shader)) {
    CE_API_ERROR("Failed to load shader '{}' from '{}'", metaData.AssetName, metaData.SourceFilePath.generic_string());
    return nullptr;
  }
  if (!shader->Compile())
    CE_API_WARN("Shader '{}' doesn't compile:\n{}", metaData.AssetName, shader->GetErrors());
  return shader;
}

} // namespace CatEngine
