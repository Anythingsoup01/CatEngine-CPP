#include "cepch.h" // IWYU pragma: keep
#include "EditorAssetManager.h"

#include "AssetImporter.h"
#include "AssetPostprocessor.h"

#include "Assets/TextureAtlas/TextureAtlas.h"
#include "Assets/TextureAtlas/AtlasSerializer.h"

#include "CatEngine/Core/Application.h"
#include "CatEngine/Core/Formatter.h"
#include "CatEngine/Editor/PanelManager.h"
#include "CatEngine/Editor/Panels/ConsolePanel.h"
#include "CatEngine/Prefab/PrefabManager.h"
#include "CatEngine/Project/Project.h"

#include <yaml-cpp/yaml.h>

namespace CatEngine {

EditorAssetManager::~EditorAssetManager() {
  m_AssetRegistry.clear();
  m_LoadedAssets.clear();
}
void EditorAssetManager::Init() {
  std::filesystem::path absPath = std::filesystem::absolute(Project::GetAssetDirectory());
  m_FileWatcher.Init(absPath);
}

void EditorAssetManager::Poll() {
  std::vector<Capybara::FileChangeEvent> changes = m_FileWatcher.Poll();

  if (changes.empty())
    return;

  for (const auto &change : changes) {
    if (change.Path.extension() != ".catprefab")
      continue;

    switch (change.type) {
      case Capybara::FileChangeEvent::Modified:
      case Capybara::FileChangeEvent::Created: {
        AssetPostprocessor::OnFileModified(change.Path);
      }
      case Capybara::FileChangeEvent::Deleted:
      break;
    }
  }
}

static std::unordered_map<std::filesystem::path, AssetType> s_AssetExtensionMap = {
  {".catscene", AssetType::Scene},
  {".png", AssetType::Texture2D},
  {".jpg", AssetType::Texture2D},
  {".jpeg", AssetType::Texture2D},
  {".catprefab", AssetType::Prefab},
  {".cattextureatlas", AssetType::TextureAtlas},

};

static AssetType
GetAssetTypeFromFileExtension(const std::filesystem::path &path) {
  if (s_AssetExtensionMap.find(path.extension()) == s_AssetExtensionMap.end()) {
    CE_API_WARN("Extension cannot '{}' be found!", path.extension().c_str());
    return AssetType::None;
  }

  return s_AssetExtensionMap[path.extension()];
}

Ref<Asset> EditorAssetManager::GetAsset(AssetHandle handle) {
  // Check if handle is valid
  if (!IsAssetHandleValid(handle))
    return nullptr;
  // Check if asset needs load
  Ref<Asset> asset;
  if (IsAssetLoaded(handle)) {
    asset = m_LoadedAssets[handle];
  } else {
    // Load Asset
    const Asset::MetaData &metaData = GetMetaData(handle);
    asset = AssetImporter::ImportAsset(handle, metaData);
    if (!asset) {
      CE_API_ERROR("EditorAssetManager::GetAsset - Asset Import Failed!");
    } // import failed

    m_LoadedAssets[handle] = asset;
  }
  // Return Asset
  return asset;
}

bool EditorAssetManager::IsAssetHandleValid(AssetHandle handle) const {
  return m_AssetRegistry.find(handle) != m_AssetRegistry.end();
}

bool EditorAssetManager::IsAssetLoaded(AssetHandle handle) const {
  return m_LoadedAssets.find(handle) != m_LoadedAssets.end();
}

AssetType EditorAssetManager::GetAssetType(AssetHandle handle) const {

  if (!IsAssetHandleValid(handle))
    return AssetType::None;

  return m_AssetRegistry.at(handle).Type;
}
AssetHandle EditorAssetManager::GetAssetHandle(const uint32_t &fileHash) const {
  if (!m_AssetRegistryFileMap.contains(fileHash))
    return {0};

  return m_AssetRegistryFileMap.at(fileHash);
}
Asset::MetaData EditorAssetManager::GetAssetMetaData(const uint32_t &fileHash) const {
  if (!m_AssetRegistryFileMap.contains(fileHash))
    return {};

  return m_AssetRegistry.at(m_AssetRegistryFileMap.at(fileHash));
}

AssetHandle EditorAssetManager::ImportNewAsset(const std::filesystem::path &filePath, const AssetHandle &rootTexture) {
  AssetHandle handle;
  Asset::MetaData metaData;

  metaData.SourceFilePath = filePath;
  metaData.Type = GetAssetTypeFromFileExtension(filePath);
  metaData.RootTexture = rootTexture;
  std::string fileName = filePath.filename().string();
  size_t extensionPos = fileName.find('.');
  fileName = fileName.erase(extensionPos);
  metaData.AssetName = fileName;

  std::filesystem::path assetPath = filePath;
  switch (metaData.Type) {
    case AssetType::Scene: {
      assetPath = assetPath.replace_extension(".catsceneasset");
      break;
    }
    case AssetType::Texture2D: {
      assetPath = assetPath.replace_extension(".cattextureasset");
      break;
    }
    case AssetType::TextureAtlas: {
      assetPath = assetPath.replace_extension(".cattextureatlasasset");
      break;
    }
    case AssetType::Prefab: {
      assetPath = assetPath.replace_extension(".catprefabasset");
      break;
    }
    default:
      break;
  }

  metaData.FilePath = assetPath;

  Ref<Asset> asset = AssetImporter::ImportAsset(handle, metaData);
  if (asset) {
    asset->m_Handle = handle;
    m_LoadedAssets[handle] = asset;
    m_AssetRegistry[handle] = metaData;
    SerializeAsset(handle);
    RebuildAssetRegistry();
    return handle;
  }
  return 0;

}

AssetHandle EditorAssetManager::CreateNewAtlas(const std::filesystem::path &directory,
                                               const std::string &name, AssetHandle texture) {
  std::filesystem::path path = directory / (name + ".cattextureatlas");
  for (int i = 1; std::filesystem::exists(path); ++i)
    path = directory / (name + "_" + std::to_string(i) + ".cattextureatlas");

  Ref<TextureAtlas> empty = CreateRef<TextureAtlas>();
  if (!AtlasSerializer::Serialize(path, empty, texture))
    return 0;

  AssetHandle handle = ImportNewAsset(std::filesystem::relative(path, Project::GetAssetDirectory()), texture);
  if (handle) {
    empty->SetTexture(texture);
  }

  return handle;
}

bool EditorAssetManager::SetAtlasTexture(AssetHandle atlasHandle, AssetHandle texture) {
  if (GetAssetType(atlasHandle) != AssetType::TextureAtlas)
    return false;
  if (texture != 0 && GetAssetType(texture) != AssetType::Texture2D)
    return false; // only real textures can be a root

  Ref<TextureAtlas> atlas = std::static_pointer_cast<TextureAtlas>(GetAsset(atlasHandle));
  if (!atlas)
    return false;

  auto &metaData = GetMetaData(atlasHandle);
  metaData.RootTexture = texture;
  atlas->SetTexture(texture);

  if (!AtlasSerializer::Serialize(metaData.SourceFilePath, atlas))
    return 0;

  return atlasHandle;
}
bool EditorAssetManager::SaveAtlas(AssetHandle handle) {
  if (!IsAssetHandleValid(handle) || GetAssetType(handle) != AssetType::TextureAtlas)
    return false;

  // Only saves what is already loaded. Never loads from disk here, so a failed import can't
  // be written back over the real file.
  auto loaded = m_LoadedAssets.find(handle);
  if (loaded == m_LoadedAssets.end() || !loaded->second)
    return false;

  Ref<TextureAtlas> atlas = std::static_pointer_cast<TextureAtlas>(loaded->second);
  Asset::MetaData &metaData = m_AssetRegistry.at(handle);

  if (metaData.SourceFilePath.empty()) {
    CE_API_ERROR("SaveAtlas: '{0}' has no source file path.", metaData.AssetName);
    return false;
  }

  const std::filesystem::path target =
      std::filesystem::absolute(Project::GetAssetDirectory() / metaData.SourceFilePath);

  // Write to a temp file and rename, so a failed write can't leave a truncated atlas behind.
  std::filesystem::path temp = target;
  temp += ".tmp";

  if (!AtlasSerializer::Serialize(temp, atlas)) {
    std::error_code ignored;
    std::filesystem::remove(temp, ignored);
    if (auto console = PanelManager::Get().GetPanel<ConsolePanel>("ConsolePanel"))
      console->WriteError("Failed to save texture atlas '" + metaData.AssetName + "'");
    return false;
  }

  std::error_code ec;
  std::filesystem::rename(temp, target, ec); // replaces the existing file
  if (ec) {
    std::filesystem::remove(temp, ec);
    if (auto console = PanelManager::Get().GetPanel<ConsolePanel>("ConsolePanel"))
      console->WriteError("Failed to replace atlas file for '" + metaData.AssetName + "'");
    return false;
  }

  // The asset file holds RootTexture. Keep it matching the live atlas, then write it.
  metaData.RootTexture = atlas->GetTexture();
  SerializeAsset(handle);
  return true;
}

AssetHandle EditorAssetManager::ImportAssetFromDisk(const AssetHandle &handle, const Asset::MetaData &metaData) {
  if (!handle)
    return 0;

  Ref<Asset> asset = AssetImporter::ImportAsset(handle, metaData);
  if (asset) {
    asset->m_Handle = handle;
    m_LoadedAssets[handle] = asset;
    m_AssetRegistry[handle] = metaData;
    return handle;
  }
  return 0;
}

AssetHandle EditorAssetManager::ReloadAssetWithNewMetaData(
    const AssetHandle &handle, const Asset::MetaData &metaData) {
  if (!handle)
    return 0;

  DeleteAsset(handle, metaData.Type != AssetType::TextureAtlas, true);

  Ref<Asset> asset = AssetImporter::ImportAsset(handle, metaData);
  if (asset) {
    asset->m_Handle = handle;
    m_LoadedAssets[handle] = asset;
    m_AssetRegistry[handle] = metaData;
    SerializeAsset(handle);
    RebuildAssetRegistry();
    return handle;
  }

  if (metaData.Type == AssetType::Texture2D) {
    for (auto &[h, loaded] : m_LoadedAssets) {
      if (loaded && loaded->GetType() == AssetType::TextureAtlas)
        std::static_pointer_cast<TextureAtlas>(loaded)->SyncTextureSize();
    }
  }
  return 0;
}

bool EditorAssetManager::ReloadAssetFromDisk(const std::filesystem::path &filePath) {
  std::filesystem::path absPath = std::filesystem::absolute(filePath);
  YAML::Node data;
  try {
    data = YAML::LoadFile(absPath);
  } catch (YAML::ParserException ex) {
    Ref<ConsolePanel> console = PanelManager::Get().GetPanel<ConsolePanel>("ConsolePanel");
    console->WriteError("Failed to load asset file: " + absPath.string());
    return false;
  }

  AssetHandle handle = data["Handle"].as<AssetHandle>();
  DeleteAsset(handle, false);
  Asset::MetaData &metaData = m_AssetRegistry[handle];
  metaData.AssetName = data["Name"].as<std::string>();
  metaData.FilePath = data["FilePath"].as<std::string>();
  metaData.SourceFilePath = data["SourceFilePath"].as<std::string>();
  metaData.Type = StringToAssetType(data["Type"].as<std::string>());
  if (metaData.Type == AssetType::Texture2D) {
    metaData.TextureMinFilter = StringToTextureParameter(data["MinFilter"].as<std::string>());
    metaData.TextureMagFilter = StringToTextureParameter(data["MagFilter"].as<std::string>());
    metaData.TextureWrap = StringToTextureWrapParameter(data["WrapOption"].as<std::string>());
    metaData.TextureFormat = StringToImageFormat(data["ImageFormat"].as<std::string>());
  }

  ImportAssetFromDisk(handle, metaData);
  SerializeAsset(handle);
  uint32_t pathHash = Hash::GenerateFNVHash(absPath.generic_string());
  m_AssetRegistryFileMap[pathHash] = handle;
  return true;
}
AssetHandle EditorAssetManager::GetAssetIDFromPath(const std::filesystem::path &filePath) {
  std::filesystem::path absPath = std::filesystem::absolute(filePath);
  uint32_t pathHash = Hash::GenerateFNVHash(absPath.generic_string());
  if (!m_AssetRegistryFileMap.contains(pathHash))
    return 0;

  return m_AssetRegistryFileMap[pathHash];
}

void EditorAssetManager::DeleteAsset(AssetHandle handle, bool deleteSource, bool retainSceneFocus) {
  auto &metaData = GetMetaData(handle);
  std::filesystem::path absPath = std::filesystem::absolute(Project::GetAssetDirectory() / metaData.FilePath);
  if (std::filesystem::exists(absPath)) {
    std::filesystem::remove(absPath);
  }


  if (deleteSource) {
    switch (metaData.Type) {
      case AssetType::Prefab:
      case AssetType::Scene: {
        std::filesystem::path absSourcePath = std::filesystem::absolute(Project::GetAssetDirectory() / metaData.SourceFilePath);
        if (std::filesystem::exists(absSourcePath))
          std::filesystem::remove(absSourcePath);

        if (!retainSceneFocus) {
          auto &openScenes = Project::GetActive()->GetOpenScenes();
          for (auto it = openScenes.begin(); it != openScenes.end(); it++) {
            auto sceneHandle = *it;
          if (handle == sceneHandle) {
              openScenes.erase(it);
              break;
            }
          }

          Application::Get().OpenPreviousScene();
          break;
        }
      }
      case AssetType::TextureAtlas: {
        std::filesystem::path absSourcePath = std::filesystem::absolute(Project::GetAssetDirectory() / metaData.SourceFilePath);
        if (std::filesystem::exists(absSourcePath))
          std::filesystem::remove(absSourcePath);
        break;
      }
      default:
        break;
    }
  }

  for (auto it = m_AssetRegistryFileMap.begin(); it != m_AssetRegistryFileMap.end(); it++) {
    auto [hash, assetHandle] = *it;
    if (assetHandle == handle) {
      m_AssetRegistryFileMap.erase(it);
      break;
    }
  }

  {
    auto it = m_AssetRegistry.find(handle);
    if (it != m_AssetRegistry.end())
      m_AssetRegistry.erase(it);
  }
  {
    auto it = m_LoadedAssets.find(handle);
    if (it != m_LoadedAssets.end())
      m_LoadedAssets.erase(it);
  }



}

const Asset::MetaData &EditorAssetManager::GetMetaData(AssetHandle handle) const {
  static Asset::MetaData s_NullMetaData;
  if (!IsAssetHandleValid(handle))
    return s_NullMetaData;

  return m_AssetRegistry.at(handle);
}

Asset::MetaData &EditorAssetManager::GetMetaData(AssetHandle handle) {
  static Asset::MetaData s_NullMetaData;
  if (!IsAssetHandleValid(handle))
    return s_NullMetaData;

  return m_AssetRegistry.at(handle);
}

const std::filesystem::path &EditorAssetManager::GetFilePath(AssetHandle handle) const {
  return GetMetaData(handle).FilePath;
}

const std::filesystem::path &EditorAssetManager::GetSourceFilePath(AssetHandle handle) const {
  return GetMetaData(handle).SourceFilePath;
}

bool EditorAssetManager::IsAssetExtension(const std::string &extension) {
  if (extension == ".catsceneasset") {
    return true;
  }
  if (extension == ".cattextureasset") {
    return true;
  }
  if (extension == ".catprefabasset") {
    return true;
  }
  if (extension == ".cattextureatlasasset") {
    return true;
}

  return false;
}

void EditorAssetManager::SerializeAsset(const AssetHandle &handle) {
  auto &metaData = m_AssetRegistry.at(handle);
  std::filesystem::path path = Project::GetAssetDirectory() / metaData.FilePath;
  std::ofstream fout(path);

  metaData.LastUpdated = std::chrono::high_resolution_clock::now().time_since_epoch().count();

  YAML::Emitter out;
  out << YAML::BeginMap; // Root Begin

  out << YAML::Key << "Handle" << YAML::Value << handle;
  out << YAML::Key << "Name" << YAML::Value << metaData.AssetName;
  out << YAML::Key << "FilePath" << YAML::Value << metaData.FilePath.generic_string();
  out << YAML::Key << "SourceFilePath" << YAML::Value << metaData.SourceFilePath.generic_string();
  out << YAML::Key << "Type" << YAML::Value << AssetTypeToString(metaData.Type);
  out << YAML::Key << "LastUpdated" << YAML::Value << metaData.LastUpdated;
  if (metaData.Type == AssetType::Texture2D) {
    out << YAML::Key << "MinFilter" << YAML::Value << TextureParameterToString(metaData.TextureMinFilter);
    out << YAML::Key << "MagFilter" << YAML::Value << TextureParameterToString(metaData.TextureMagFilter);
    out << YAML::Key << "WrapOption" << YAML::Value << TextureWrapParameterToString(metaData.TextureWrap);
    out << YAML::Key << "ImageFormat" << YAML::Value << ImageFormatToString(metaData.TextureFormat);
  }
  if (metaData.Type == AssetType::TextureAtlas) {
    out << YAML::Key << "RootTexture" << YAML::Value << metaData.RootTexture;
  }

  out << YAML::EndMap; // Root End
  fout << out.c_str();
  fout.close();
}

bool EditorAssetManager::DeserializeAssetRegistry() {
  std::vector<std::filesystem::path> assetPaths;
  for (const std::filesystem::directory_entry& entry :
      std::filesystem::recursive_directory_iterator(Project::GetAssetDirectory())) {
    if (!entry.is_regular_file() || !IsAssetExtension(entry.path().extension())) {
      continue;
    }
    assetPaths.push_back(entry.path());
  }

  for (auto &path : assetPaths) {
    YAML::Node data;
    try {
      data = YAML::LoadFile(path);
    } catch (YAML::ParserException ex) {
      Ref<ConsolePanel> console = PanelManager::Get().GetPanel<ConsolePanel>("ConsolePanel");
      console->WriteError("Failed to load asset file: " + path.string());
      continue;
    }

    AssetHandle handle = data["Handle"].as<AssetHandle>();
    Asset::MetaData &metaData = m_AssetRegistry[handle];
    metaData.AssetName = data["Name"].as<std::string>();
    metaData.FilePath = data["FilePath"].as<std::string>();
    metaData.SourceFilePath = data["SourceFilePath"].as<std::string>();
    metaData.Type = StringToAssetType(data["Type"].as<std::string>());
    metaData.LastUpdated = data["LastUpdated"].as<uint64_t>(std::chrono::high_resolution_clock::now().time_since_epoch().count());
    if (metaData.Type == AssetType::Texture2D) {
      metaData.TextureMinFilter = StringToTextureParameter(data["MinFilter"].as<std::string>());
      metaData.TextureMagFilter = StringToTextureParameter(data["MagFilter"].as<std::string>());
      metaData.TextureWrap = StringToTextureWrapParameter(data["WrapOption"].as<std::string>());
      metaData.TextureFormat = StringToImageFormat(data["ImageFormat"].as<std::string>());
    }
    if (metaData.Type == AssetType::TextureAtlas) {
      metaData.RootTexture = data["RootTexture"].as<AssetHandle>(AssetHandle(0));
    }

    if (metaData.Type == AssetType::Prefab) {
      PrefabManager::Get().AddPrefab(handle);
    }

    uint32_t pathHash = Hash::GenerateFNVHash(path.generic_string());
    m_AssetRegistryFileMap[pathHash] = handle;
  }

  for (auto &[handle, metaData] : m_AssetRegistry) {
    ImportAssetFromDisk(handle, metaData);
  }

  return true;
}
void EditorAssetManager::RebuildAssetRegistry() {
  m_AssetRegistry.clear();
  m_AssetRegistryFileMap.clear();
  m_LoadedAssets.clear();

  DeserializeAssetRegistry();
}

} // namespace CatEngine
