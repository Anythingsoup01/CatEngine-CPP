#include "cepch.h" // IWYU pragma: keep
#include "AtlasImporter.h"

#include "CatEngine/AssetManager/Assets/TextureAtlas/AtlasSerializer.h"
#include "CatEngine/Editor/PanelManager.h"
#include "CatEngine/Editor/Panels/ConsolePanel.h"
#include "CatEngine/Project/Project.h"

namespace CatEngine {

Ref<TextureAtlas> AtlasImporter::ImportAtlas(AssetHandle handle, Asset::MetaData &metaData) {
  CE_PROFILE_FUNCTION();
  return ConstImportAtlas(handle, metaData);
}

Ref<TextureAtlas> AtlasImporter::ConstImportAtlas(AssetHandle handle, const Asset::MetaData &metaData) {
  CE_PROFILE_FUNCTION();

  const std::filesystem::path path = Project::GetAssetDirectory() / metaData.SourceFilePath;

  Ref<TextureAtlas> atlas = CreateRef<TextureAtlas>();
  if (!AtlasSerializer::Deserialize(path, atlas)) {
    // Returning null (not an empty atlas) so a bad read can never be saved over the real file.
    if (auto console = PanelManager::Get().GetPanel<ConsolePanel>("ConsolePanel"))
      console->WriteError("Failed to load texture atlas '" + metaData.AssetName + "' from '" +
                          metaData.SourceFilePath.generic_string() + "'");
    return nullptr;
  }

  for (const std::string &problem : atlas->Validate())
    CE_API_WARN("Atlas '{0}': {1}", metaData.AssetName, problem);

  return atlas;
}

} // namespace CatEngine
