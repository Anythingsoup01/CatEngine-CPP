#pragma once

#include "AssetManagerBase.h"

#include "CatEngine/AssetManager/Asset.h"

#include <Capybara/JIT/FileWatcher.h>


namespace CatEngine {

using AssetRegistry = std::unordered_map<AssetHandle, Asset::MetaData>;
using AssetRegistryFileMap = std::unordered_map<uint32_t, AssetHandle>;

using AssetVersionMap = std::unordered_map<AssetHandle, uint32_t>;

class EditorAssetManager : public AssetManagerBase {
public:
  ~EditorAssetManager() = default;
  virtual void Init() override;
  virtual void Poll() override;

  virtual Ref<Asset> GetAsset(AssetHandle handle) override;
  virtual bool IsAssetHandleValid(AssetHandle handle) const override;
  virtual bool IsAssetLoaded(AssetHandle handle) const override;
  virtual AssetType GetAssetType(AssetHandle handle) const override;
  virtual AssetHandle GetAssetHandle(const uint32_t &fileHash) const override;
  virtual Asset::MetaData GetAssetMetaData(const uint32_t &fileHash) const override;

  // Creates the asset file for an existing source file. `configure` edits the metadata before
  // the first import, e.g. [&](Asset::MetaData &m) { m.RootTexture = texture; }
  AssetHandle ImportNewAsset(const std::filesystem::path &sourcePath,
                             const std::function<void(Asset::MetaData &)> &configure = {});

  // Used when loading an asset from disk
  AssetHandle ImportAssetFromDisk(const AssetHandle &handle, const Asset::MetaData &metaData);

  // Re-imports a registered asset from its source in place. Bumps its version.
  bool Reimport(AssetHandle handle);

  // Applies edited metadata (rename, settings, moved paths), saves the asset file, re-imports.
  // Files are NOT moved here; callers that rename or move files do that first.
  AssetHandle ReloadAssetWithNewMetaData(const AssetHandle &handle, const Asset::MetaData &metaData);

  // The asset file changed on disk: re-read it and re-import.
  bool ReloadAssetFromDisk(const std::filesystem::path &assetFilePath);

  void DeleteAsset(AssetHandle handle, bool deleteSource = true, bool retainSceneFocus = false);

  const Asset::MetaData &GetMetaData(AssetHandle handle) const;
  Asset::MetaData &GetMetaData(AssetHandle handle);
  const std::filesystem::path &GetFilePath(AssetHandle handle) const;
  const std::filesystem::path &GetSourceFilePath(AssetHandle handle) const;
  const AssetRegistry &GetAssetRegistry() const { return m_AssetRegistry; }
  // Any asset (a scene, a material...) has changes not yet saved.
  bool HasUnsavedChanges() const;

  // Versions
  uint32_t GetVersion(AssetHandle handle) const;  // 0 if not loaded
  bool IsDirty(AssetHandle handle) const;         // unsaved changes in memory
  void MarkDirty(AssetHandle handle);
  bool SaveAsset(AssetHandle handle);
  // An asset file that came with its source from elsewhere (a package): registered under its own
  // handle (a new one only if that's taken), its paths set to where it is now. 0 if unreadable.
  AssetHandle AdoptAssetFile(const std::filesystem::path &assetFile);             // false if not loaded, read-only, or the write failed
  int SaveDirty();                                // returns how many were saved

  // Working Copy of Assets
  void SetWorkingCopy(AssetHandle h, const Ref<Asset> &copy) { m_WorkingCopies[h] = copy; }
  // Whether `asset` is what saving `h` would write (the editor's working copy, or else the loaded
  // asset): a copy of it (the play scene) isn't, and its changes are nothing to save.
  bool IsSaveSource(AssetHandle h, const Asset *asset) const { return asset && GetSaveSource(h).get() == asset; }
  void ClearWorkingCopy(AssetHandle h) { m_WorkingCopies.erase(h); }


  void SerializeAsset(const AssetHandle &handle); // writes the .cat*asset metadata file

  bool DeserializeAssetRegistry();                // scans the asset directory and imports everything
  void RebuildAssetRegistry();                    // full wipe, then scan

  // Engine assets: read-only assets shipped in Resources/ (currently Resources/Fonts/*.ttf|otf).
  // They are not part of the project: no asset file is written, they never appear in
  // GetAssetRegistry() or the asset browser, and they can't be deleted, edited or reimported.
  // GetAsset, IsAssetHandleValid, GetAssetType and GetMetaData all resolve them.
  // Handles come from the file's path, so they stay the same across sessions and projects.
  void LoadEngineAssets();
  bool IsEngineAsset(AssetHandle handle) const { return m_EngineRegistry.contains(handle); }
  const AssetRegistry &GetEngineAssetRegistry() const { return m_EngineRegistry; }
  std::vector<AssetHandle> GetEngineFonts() const;  // sorted by name
  // Resources/Fonts/Default.* if present, else the first engine font, else 0.
  AssetHandle GetDefaultFont() const { return m_DefaultFont; }
  static AssetHandle EngineAssetHandle(const std::filesystem::path &resourcePath);

private:
  bool CommitImport(AssetHandle handle, const Ref<Asset> &asset, const Asset::MetaData &metaData,
                    bool isReimport = false);

  Ref<Asset> GetSaveSource(AssetHandle h) const;   // working copy if alive, else loaded asset
private:
  AssetRegistry m_AssetRegistry;
  AssetRegistryFileMap m_AssetRegistryFileMap; // hash(absolute asset file path) -> handle
  AssetMap m_LoadedAssets;

  AssetVersionMap m_SavedVersions; // version at the last save or import: differs from live = dirty
  AssetVersionMap m_VersionFloor;  // highest version a handle ever had; survives rebuilds

  std::unordered_map<AssetHandle, std::weak_ptr<Asset>> m_WorkingCopies;

  AssetRegistry m_EngineRegistry;
  AssetMap m_LoadedEngineAssets;
  AssetHandle m_DefaultFont = 0;

  Capybara::FileWatcher m_FileWatcher;
};

} // namespace CatEngine
