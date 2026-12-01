#include "cepch.h" // IWYU pragma: keep
#include "FontImporter.h"

#include "CatEngine/Editor/PanelManager.h"
#include "CatEngine/Editor/Panels/ConsolePanel.h"
#include "CatEngine/Project/Project.h"

namespace CatEngine {

Ref<Font> FontImporter::ImportFont(AssetHandle handle, Asset::MetaData &metaData) {
  CE_PROFILE_FUNCTION();
  return ConstImportFont(handle, metaData);
}

// Bakes the font from its source file. This runs on every load, so the atlas is always in step with
// the .ttf and the bake settings in the metadata.
Ref<Font> FontImporter::ConstImportFont(AssetHandle handle, const Asset::MetaData &metaData) {
  CE_PROFILE_FUNCTION();

  const std::filesystem::path path = Project::GetAssetDirectory() / metaData.SourceFilePath;

  // Null on failure, so a bad bake never replaces a font that loaded fine (see Reimport).
  Ref<Font> font = Font::Create(path, Font::SettingsFromMeta(metaData));
  if (!font) {
    if (auto console = PanelManager::Get().GetPanel<ConsolePanel>("ConsolePanel"))
      console->WriteError("Failed to bake font '" + metaData.AssetName + "' from '" +
                          metaData.SourceFilePath.generic_string() + "'");
    return nullptr;
  }
  return font;
}

} // namespace CatEngine
