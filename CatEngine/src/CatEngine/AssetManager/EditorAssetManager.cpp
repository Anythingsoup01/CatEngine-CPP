#include "cepch.h" // IWYU pragma: keep
#include "EditorAssetManager.h"

#include "AssetImporter.h"
#include "AssetPostprocessor.h"
#include "AssetTypeInfo.h"

#include "Assets/TextureAtlas/TextureAtlas.h"

#include "CatEngine/Core/Application.h"
#include "CatEngine/Core/Formatter.h"
#include "CatEngine/Editor/PanelManager.h"
#include "CatEngine/Editor/Panels/ConsolePanel.h"
#include "CatEngine/Prefab/Prefab.h"
#include "CatEngine/Prefab/PrefabManager.h"
#include "CatEngine/Project/Project.h"

#include <yaml-cpp/yaml.h>

namespace CatEngine {

uint32_t PathHash(const std::filesystem::path &p) {
  return Hash::GenerateFNVHash(std::filesystem::absolute(p).generic_string());
}

std::filesystem::path AssetRoot() { return Project::GetAssetDirectory(); }

void RemoveIfExists(const std::filesystem::path &p) {
  std::error_code ec;
  if (!p.empty() && std::filesystem::exists(p, ec))
    std::filesystem::remove(p, ec);
}

void ConsoleError(const std::string &message) {
  CE_API_ERROR("{}", message);
  if (auto console = PanelManager::Get().GetPanel<ConsolePanel>("ConsolePanel"))
    console->WriteError(message);
}

static bool ReadAssetFile(const std::filesystem::path &path, AssetHandle &handle, Asset::MetaData &meta) {
  YAML::Node data;
  try {
    data = YAML::LoadFile(path.string());
  } catch (const YAML::Exception &) {   // parse errors and missing files
    return false;
  }

  if (!data["Handle"] || !data["Type"])
    return false;

  handle = data["Handle"].as<AssetHandle>();
  meta.AssetName = data["Name"].as<std::string>("");
  meta.FilePath = data["FilePath"].as<std::string>("");
  meta.SourceFilePath = data["SourceFilePath"].as<std::string>("");
  meta.Type = AssetTypes::FromString(data["Type"].as<std::string>());
  meta.Version = data["Version"].as<uint32_t>(0);

  if (const AssetTypeInfo *t = AssetTypes::Get(meta.Type); t && t->ReadMeta)
    t->ReadMeta(data, meta);
  return meta.Type != AssetType::None;
}

void EditorAssetManager::Init() {
  m_FileWatcher.Init(std::filesystem::absolute(AssetRoot()));
}

void EditorAssetManager::Poll() {
  // Prefab sources hot-reload for now. The version-driven reimport replaces this.
  for (const auto &change : m_FileWatcher.Poll()) {
    if (change.Path.extension() != ".catprefab")
      continue;
    if (change.type == Capybara::FileChangeEvent::Modified ||
        change.type == Capybara::FileChangeEvent::Created)
      AssetPostprocessor::OnFileModified(change.Path);
  }
}

Ref<Asset> EditorAssetManager::GetAsset(AssetHandle handle) {
  if (!IsAssetHandleValid(handle))
    return nullptr;

  if (auto it = m_LoadedAssets.find(handle); it != m_LoadedAssets.end() && it->second)
    return it->second;

  const Asset::MetaData metaData = GetMetaData(handle); // copy: the commit rewrites the registry entry
  Ref<Asset> asset = AssetImporter::ImportAsset(handle, metaData);
  if (!CommitImport(handle, asset, metaData)) {
    ConsoleError("Asset import failed for '" + metaData.AssetName + "'");
    return nullptr; // not cached, so a later call can retry
  }
  return asset;
}

bool EditorAssetManager::IsAssetHandleValid(AssetHandle handle) const {
  return m_AssetRegistry.contains(handle);
}

bool EditorAssetManager::IsAssetLoaded(AssetHandle handle) const {
  auto it = m_LoadedAssets.find(handle);
  return it != m_LoadedAssets.end() && it->second;
}

AssetType EditorAssetManager::GetAssetType(AssetHandle handle) const {
  auto it = m_AssetRegistry.find(handle);
  return it != m_AssetRegistry.end() ? it->second.Type : AssetType::None;
}

AssetHandle EditorAssetManager::GetAssetHandle(const uint32_t &fileHash) const {
  auto it = m_AssetRegistryFileMap.find(fileHash);
  return it != m_AssetRegistryFileMap.end() ? it->second : AssetHandle(0);
}

Asset::MetaData EditorAssetManager::GetAssetMetaData(const uint32_t &fileHash) const {
  auto it = m_AssetRegistryFileMap.find(fileHash);
  return it != m_AssetRegistryFileMap.end() ? GetMetaData(it->second) : Asset::MetaData{};
}

AssetHandle EditorAssetManager::ImportNewAsset(const std::filesystem::path &sourcePath,
                                               const std::function<void(Asset::MetaData &)> &configure) {
  const AssetTypeInfo *type = AssetTypes::FindBySourceExtension(sourcePath.extension().string());
  if (!type) {
    CE_API_WARN("No asset type for extension '{}'", sourcePath.extension().string());
    return 0;
  }

  // Paths are stored relative to the asset directory, even if the caller passed an absolute one.
  std::filesystem::path relativeSource = sourcePath;
  if (sourcePath.is_absolute())
    relativeSource = std::filesystem::relative(sourcePath, std::filesystem::absolute(AssetRoot()));

  AssetHandle handle; // a fresh handle
  Asset::MetaData metaData;
  metaData.Type = type->Type;
  metaData.AssetName = relativeSource.stem().string();
  metaData.SourceFilePath = relativeSource;
  metaData.FilePath = relativeSource;
  metaData.FilePath.replace_extension(type->AssetExtension);
  if (configure)
    configure(metaData);

  if (!CommitImport(handle, AssetImporter::ImportAsset(handle, metaData), metaData))
    return 0;

  SerializeAsset(handle);
  m_AssetRegistryFileMap[PathHash(AssetRoot() / metaData.FilePath)] = handle;
  return handle;
}

AssetHandle EditorAssetManager::ImportAssetFromDisk(const AssetHandle &handle, const Asset::MetaData &metaData) {
  if (!handle)
    return 0;
  return CommitImport(handle, AssetImporter::ImportAsset(handle, metaData), metaData);
}

bool EditorAssetManager::Reimport(AssetHandle handle) {
  if (!IsAssetHandleValid(handle))
    return false;

  const Asset::MetaData metaData = m_AssetRegistry.at(handle); // copy: the commit rewrites the entry
  Ref<Asset> asset = AssetImporter::ImportAsset(handle, metaData);
  if (!CommitImport(handle, asset, metaData, /*isReimport*/ true)) {
    ConsoleError("Reimport failed for '" + metaData.AssetName + "'. The previous version is still loaded.");
    return false; // the old loaded asset is untouched
  }

  // Atlases cache their texture's size. Refresh them until dependency tracking does this.
  if (metaData.Type == AssetType::Texture2D) {
    for (auto &[h, loaded] : m_LoadedAssets)
      if (loaded && loaded->GetType() == AssetType::TextureAtlas)
        std::static_pointer_cast<TextureAtlas>(loaded)->SyncTextureSize();
  }
  return true;
}

AssetHandle EditorAssetManager::ReloadAssetWithNewMetaData(const AssetHandle &handle, const Asset::MetaData &metaData) {
  if (!IsAssetHandleValid(handle))
    return 0;

  const Asset::MetaData previous = m_AssetRegistry.at(handle);

  // The asset file may have moved or been renamed.
  if (previous.FilePath != metaData.FilePath)
    RemoveIfExists(AssetRoot() / previous.FilePath);
  std::erase_if(m_AssetRegistryFileMap, [&](const auto &kv) { return kv.second == handle; });

  m_AssetRegistry[handle] = metaData;
  m_AssetRegistryFileMap[PathHash(AssetRoot() / metaData.FilePath)] = handle;

  if (!Reimport(handle)) {
    m_AssetRegistry[handle] = previous; // keep the registry consistent with what is loaded
    m_AssetRegistryFileMap[PathHash(AssetRoot() / previous.FilePath)] = handle;
    return 0;
  }

  SerializeAsset(handle); // after the reimport, so the new version is what gets written
  return handle;
}

bool EditorAssetManager::ReloadAssetFromDisk(const std::filesystem::path &assetFilePath) {
  const std::filesystem::path absPath = std::filesystem::absolute(assetFilePath);

  AssetHandle handle;
  Asset::MetaData parsed;
  if (!ReadAssetFile(absPath, handle, parsed)) {
    ConsoleError("Failed to load asset file: " + absPath.string());
    return false;
  }

  m_AssetRegistry[handle] = std::move(parsed);
  m_AssetRegistryFileMap[PathHash(absPath)] = handle;
  return Reimport(handle);
}

void EditorAssetManager::DeleteAsset(AssetHandle handle, bool deleteSource, bool retainSceneFocus) {
  if (!IsAssetHandleValid(handle))
    return;

  const Asset::MetaData metaData = m_AssetRegistry.at(handle); // copy: erased below
  const AssetTypeInfo *type = AssetTypes::Get(metaData.Type);

  RemoveIfExists(AssetRoot() / metaData.FilePath);
  if (deleteSource && type && type->EditorOwnsSource)
    RemoveIfExists(AssetRoot() / metaData.SourceFilePath); // user files (.png, .ttf) are left alone

  std::erase_if(m_AssetRegistryFileMap, [&](const auto &kv) { return kv.second == handle; });
  m_AssetRegistry.erase(handle);
  m_LoadedAssets.erase(handle);
  m_SavedVersions.erase(handle); // m_VersionFloor stays on purpose
  m_WorkingCopies.erase(handle);

  const bool isScene = metaData.Type == AssetType::Scene || metaData.Type == AssetType::Prefab;
  if (deleteSource && isScene && !retainSceneFocus) {
    auto &openScenes = Project::GetActive()->GetOpenScenes();
    std::erase(openScenes, handle);
    Application::Get().OpenPreviousScene();
  }
}

const Asset::MetaData &EditorAssetManager::GetMetaData(AssetHandle handle) const {
  static Asset::MetaData s_Null;
  auto it = m_AssetRegistry.find(handle);
  return it != m_AssetRegistry.end() ? it->second : s_Null;
}

Asset::MetaData &EditorAssetManager::GetMetaData(AssetHandle handle) {
  static Asset::MetaData s_Null;
  auto it = m_AssetRegistry.find(handle);
  return it != m_AssetRegistry.end() ? it->second : s_Null;
}

const std::filesystem::path &EditorAssetManager::GetFilePath(AssetHandle handle) const {
  return GetMetaData(handle).FilePath;
}

const std::filesystem::path &EditorAssetManager::GetSourceFilePath(AssetHandle handle) const {
  return GetMetaData(handle).SourceFilePath;
}

uint32_t EditorAssetManager::GetVersion(AssetHandle handle) const {
  auto it = m_LoadedAssets.find(handle);
  return (it != m_LoadedAssets.end() && it->second) ? it->second->GetVersion() : 0;
}

bool EditorAssetManager::IsDirty(AssetHandle handle) const {
  Ref<Asset> src = GetSaveSource(handle);
  return src && src->m_AssetDirty;
}

void EditorAssetManager::MarkDirty(AssetHandle handle) {
  Ref<Asset> src = GetSaveSource(handle);
  if (src)
    src->m_AssetDirty = true;
}

bool EditorAssetManager::SaveAsset(AssetHandle handle) {
  if (!IsAssetHandleValid(handle))
    return false;

  Ref<Asset> source = GetSaveSource(handle);
  if (!source) return false;
  if (!source->m_AssetDirty) return true;

  const Asset::MetaData &metaData = m_AssetRegistry.at(handle);
  const AssetTypeInfo *type = AssetTypes::Get(metaData.Type);
  if (!type || !type->Save || metaData.SourceFilePath.empty())
    return false; // read-only source (texture, font)

  const std::filesystem::path target = std::filesystem::absolute(AssetRoot() / metaData.SourceFilePath);
  std::filesystem::path temp = target;
  temp += ".tmp";

  auto fail = [&](const char *why) {
    RemoveIfExists(temp);
    ConsoleError(std::string(why) + " '" + metaData.AssetName + "'");
    return false;
  };

  if (!type->Save(source, temp))
    return fail("Failed to save");

  std::error_code ec;
  std::filesystem::rename(temp, target, ec); // atomic replace on Linux
  if (ec)
    return fail("Failed to replace the source file of");

  source->m_AssetDirty = false;              // only now is the edit actually on disk

  // The edit copy is a separate object, so the loaded original is stale until it is re-read.
  // When the loaded asset was saved directly, it already matches the file.
  auto loaded = m_LoadedAssets.find(handle);
  if (loaded != m_LoadedAssets.end() && loaded->second != source) {
    if (!Reimport(handle))
      return false; // Reimport already reported it; the file is saved but the original is stale
  }

  SerializeAsset(handle); // asset file: metadata, new version
  return true;
}

int EditorAssetManager::SaveDirty() {
  std::vector<AssetHandle> dirty;
  for (const auto &[handle, asset] : m_LoadedAssets)
    if (IsDirty(handle))
      dirty.push_back(handle); // collected first: saving touches the maps
  int saved = 0;
  for (AssetHandle h : dirty)
    if (SaveAsset(h))
      ++saved;
  return saved;
}

void EditorAssetManager::SerializeAsset(const AssetHandle &handle) {
  auto meta = m_AssetRegistry.find(handle);
  if (meta == m_AssetRegistry.end())
    return;
  Asset::MetaData &metaData = meta->second;

  YAML::Emitter out;
  out << YAML::BeginMap;
  out << YAML::Key << "Handle" << YAML::Value << handle;
  out << YAML::Key << "Name" << YAML::Value << metaData.AssetName;
  out << YAML::Key << "FilePath" << YAML::Value << metaData.FilePath.generic_string();
  out << YAML::Key << "SourceFilePath" << YAML::Value << metaData.SourceFilePath.generic_string();
  out << YAML::Key << "Type" << YAML::Value << AssetTypes::ToString(metaData.Type);
  out << YAML::Key << "Version" << YAML::Value << GetVersion(handle);

  if (const AssetTypeInfo *t = AssetTypes::Get(metaData.Type); t && t->WriteMeta)
    t->WriteMeta(out, metaData);
  out << YAML::EndMap;

  std::ofstream fout(AssetRoot() / metaData.FilePath); // opened last: a failure above can't truncate the file
  fout << out.c_str();
}

bool EditorAssetManager::DeserializeAssetRegistry() {
  std::vector<std::filesystem::path> assetFiles;
  std::error_code ec;
  for (const auto &entry : std::filesystem::recursive_directory_iterator(AssetRoot(), ec))
    if (entry.is_regular_file() && AssetTypes::IsAssetExtension(entry.path().extension().string()))
      assetFiles.push_back(entry.path());

  for (const auto &path : assetFiles) {
    AssetHandle handle;
    Asset::MetaData parsed;
    if (!ReadAssetFile(path, handle, parsed)) {
      ConsoleError("Failed to load asset file: " + path.string());
      continue;
    }

    if (parsed.Version > 0) // versions persist across sessions
      m_VersionFloor[handle] = std::max(m_VersionFloor[handle], parsed.Version);

    if (parsed.Type == AssetType::Prefab)
      PrefabManager::Get().AddPrefab(handle); // TODO: move into a type hook

    m_AssetRegistry[handle] = std::move(parsed);
    m_AssetRegistryFileMap[PathHash(path)] = handle;
  }

  // Import from a copy: imports rewrite registry entries.
  const AssetRegistry snapshot = m_AssetRegistry;
  for (const auto &[handle, metaData] : snapshot)
    ImportAssetFromDisk(handle, metaData);

  return true;
}

void EditorAssetManager::RebuildAssetRegistry() {
  m_AssetRegistry.clear();
  m_AssetRegistryFileMap.clear();
  m_LoadedAssets.clear();
  m_SavedVersions.clear(); // m_VersionFloor survives, so versions keep rising

  DeserializeAssetRegistry();
}

bool EditorAssetManager::CommitImport(AssetHandle handle, const Ref<Asset> &asset,
                                      const Asset::MetaData &metaData, bool isReimport) {
  if (!asset)
    return false;

  asset->m_Handle = handle;
  if (metaData.Type == AssetType::Prefab) {
    Ref<Prefab> prefab = (Ref<Prefab> &)asset;
    prefab->GetScene()->SetAssetHandle(prefab->GetAssetHandle());
    prefab->GetScene()->SetPrefabScene(true);
  }

  // A first load starts at 1 (or the version saved in the file). A rebuild reloading the same
  // content keeps it. Only a real reimport moves it up, so anything cached against the old
  // version can tell the asset changed.
  uint32_t version = 1;
  if (auto floor = m_VersionFloor.find(handle); floor != m_VersionFloor.end())
    version = std::max(floor->second, 1u) + (isReimport ? 1u : 0u);

  asset->m_Version = version;
  m_VersionFloor[handle] = version;
  m_SavedVersions[handle] = version;
  asset->m_AssetDirty = false;

  m_LoadedAssets[handle] = asset;
  m_AssetRegistry[handle] = metaData;
  return true;
}

Ref<Asset> EditorAssetManager::GetSaveSource(AssetHandle h) const {
  if (auto it = m_WorkingCopies.find(h); it != m_WorkingCopies.end())
    if (Ref<Asset> copy = it->second.lock()) return copy;
  auto loaded = m_LoadedAssets.find(h);
  return loaded != m_LoadedAssets.end() ? loaded->second : nullptr;
}

} // namespace CatEngine
