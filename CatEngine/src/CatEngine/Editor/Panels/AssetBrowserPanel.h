#pragma once

#include "CatEngine/Editor/EditorPanel.h"

#include <imgui.h>

namespace CatEngine {
// Unity-style project browser: a folder tree on the left, the open folder's contents on the
// right (breadcrumbs + search above, icon-size slider in the footer, bottom right). Sliding the
// size all the way left switches to a one-row-per-item list.
class AssetBrowserPanel : public EditorPanel {
public:
  AssetBrowserPanel();

  Ref<Scene> GetSceneContext() { return m_SceneContext; }
  virtual void SetSceneContext(const Ref<Scene> &context) override;

  virtual void OnImGuiRender(bool &isOpen) override;
  virtual void OnEvent(Event &e) override {};

  void SetCurrentDirectory(const std::filesystem::path &dir) {
    m_CurrentDirectory = dir;
    m_ExpandTreeToCurrent = true;
  }

  const std::filesystem::path &GetCurrentDirectory() const { return m_CurrentDirectory; }

  void SetSelectionHandle(const AssetHandle &handle = 0) {
    m_SelectionContext = handle;
  }

  // The icon size. (The open folder is the project's: Project::GetConfig().LastLoadedAssetPath.)
  void SaveState(YAML::Emitter &out) const override;
  void LoadState(const YAML::Node &state) override;

private:
  // ---- Layout ----
  void DrawFolderTree(const std::filesystem::path &dir, bool isRoot);
  void DrawBreadcrumbs();
  void DrawContents(); // the grid / list of the open folder
  void DrawFooter(size_t itemCount);
  void DrawBackgroundContextMenu();

  // Folder changes are applied between frames: the contents are being iterated while drawn.
  void NavigateTo(const std::filesystem::path &dir);
  void CreateFolder(const std::filesystem::path &parent);

  void DrawAsset(const AssetHandle &handle, const std::filesystem::path &entryPath);
  void DrawRegularFile(const bool &isDirectory, const std::filesystem::path &fileName);

  void DrawAtlasRegions(const AssetHandle &handle);
  void DrawTextureMaps(const AssetHandle &handle); // a texture's maps (TextureSet), as tiles after it

  void MoveAssetTarget(const std::filesystem::path &targetPath);
  std::filesystem::path ResolveUniqueFilePath(const std::filesystem::path &targetPath, const std::filesystem::path &fileName);

  // "Create Script": asks for a class name, then writes <Name>.h/.cpp from
  // Resources/Templates/Script.{h,cpp}.template into the current folder.
  void DrawNewScriptPopup();
  // "Create Texture": a blank PNG (name, size, colour) here, opened to paint (Texture Editor).
  void DrawNewTexturePopup();
  bool m_OpenNewTexturePopup = false;
  std::string m_NewTextureName = "NewTexture";
  int m_NewTextureSize[2] = {2, 2}; // indices into 128..4096
  float m_NewTextureColor[4] = {1.0f, 1.0f, 1.0f, 1.0f};
  bool CreateScript(const std::string &className, std::string &error);

private:
  Ref<Scene> m_SceneContext;
  std::filesystem::path m_CurrentDirectory;
  std::filesystem::path m_PendingDirectory; // applied at the start of the next frame
  bool m_ExpandTreeToCurrent = true;        // the tree opens down to the current folder

  AssetHandle m_SelectionContext = 0;
  std::string m_SelectedPath;      // the highlighted item in the contents (generic path)

  // Several items selected (Ctrl+click toggles, Shift+click takes the range from the last one
  // clicked); a right-click inside the selection offers what can be done to all of them.
  struct Entry {
    std::filesystem::path Path; // the file (an asset's: its asset file)
    AssetHandle Handle = 0;     // 0: a plain file
    bool Directory = false;
  };
  std::unordered_set<std::string> m_MultiSelected;
  std::vector<std::string> m_ItemOrder, m_LastItemOrder; // as drawn this frame / the last
  std::unordered_map<std::string, Entry> m_Items;        // what each key is (this frame's)
  void NoteItem(const std::string &key, Entry entry);
  void ClickItem(const std::string &key, bool rightClick);
  bool IsItemSelected(const std::string &key) const { return m_SelectedPath == key || m_MultiSelected.contains(key); }
  bool IsInMultiSelection(const std::string &key) const { return m_MultiSelected.size() > 1 && m_MultiSelected.contains(key); }
  // The context menu for a multi-selection. True if it drew (the single item's isn't).
  bool DrawBulkMenu(const std::string &key);
  std::string m_RenameRequestPath; // a just-created folder starts in rename mode
  std::string m_SearchFilter;

  std::unordered_set<AssetHandle> m_ExpandedAtlases; // (and textures showing their maps)

  // Saved with the panel's state (EditorLayout.yaml). At kListViewSize the contents are a list.
  float m_ThumbnailSize = 75.0f;
  static constexpr float kListViewSize = 28.0f;
  static constexpr float kMaxThumbnailSize = 192.0f;
  bool ListView() const { return m_ThumbnailSize <= kListViewSize; }
  void SetThumbnailSize(float size);

  bool m_OpenNewScriptPopup = false; // opened from the context menu, shown next frame at window scope
  std::string m_NewScriptName;
  std::string m_NewScriptError;

  // Tiles use their own square padding (the editor style's FramePadding isn't square) and are
  // centred in their grid cell.
  static constexpr float kTilePadding = 4.0f;
  static constexpr float kTileGap = 10.0f;
  float TileWidth() const { return m_ThumbnailSize + kTilePadding * 2.0f; }
  void CenterTile() const;
  void TileLabel(const std::string &text) const; // centred under the icon, up to two lines
  // List view: one full-width selectable row with the icon and name drawn on it. It is the last
  // item afterwards, so drag/drop, context menus and double clicks attach to it.
  bool ListRow(const char *id, ImTextureID icon, const std::string &name, bool selected, bool renaming);

  friend class ContentBrowserPanel;
};
} // namespace CatEngine
