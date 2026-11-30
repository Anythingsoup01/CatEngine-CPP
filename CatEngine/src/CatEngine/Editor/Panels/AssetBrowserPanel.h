#pragma once

#include "CatEngine/Editor/EditorPanel.h"

namespace CatEngine {
class AssetBrowserPanel : public EditorPanel {
public:
  AssetBrowserPanel();

  Ref<Scene> GetSceneContext() { return m_SceneContext; }
  virtual void SetSceneContext(const Ref<Scene> &context) override;

  virtual void OnImGuiRender(bool &isOpen) override;
  virtual void OnEvent(Event &e) override {};

  void SetCurrentDirectory(const std::filesystem::path &dir) { m_CurrentDirectory = dir; }

  const std::filesystem::path &GetCurrentDirectory() const { return m_CurrentDirectory; }

  void SetSelectionHandle(const AssetHandle &handle = 0) {
    m_SelectionContext = handle;
  }

private:
  void DrawAsset(const AssetHandle &handle);
  void DrawRegularFile(const bool &isDirectory, const std::filesystem::path &fileName);

  void DrawAtlasRegions(const AssetHandle &handle);


  void MoveAssetTarget(const std::filesystem::path &targetPath);
  std::filesystem::path ResolveUniqueFilePath(const std::filesystem::path &targetPath, const std::filesystem::path &fileName);

private:
  Ref<Scene> m_SceneContext;
  std::filesystem::path m_CurrentDirectory;

  AssetHandle m_SelectionContext = 0;

  std::unordered_set<AssetHandle> m_ExpandedAtlases;

  float m_ThumbnailSize = 75.0f;

  // Tiles use their own square padding (the editor style's FramePadding isn't square) and are
  // centred in their grid cell.
  static constexpr float kTilePadding = 4.0f;
  static constexpr float kTileGap = 10.0f;
  float TileWidth() const { return m_ThumbnailSize + kTilePadding * 2.0f; }
  void CenterTile() const;
  void TileLabel(const std::string &text) const; // centred under the icon, up to two lines

  friend class ContentBrowserPanel;
};
} // namespace CatEngine
