#pragma once

#include "CatEngine/AssetManager/Asset.h"
#include "CatEngine/Editor/EditorPanel.h"

#include "CatEngine/Scene/Entity.h"
#include "CatEngine/Scene/Scene.h"

namespace CatEngine {

class InspectorPanel : public EditorPanel {
public:
  InspectorPanel() = default;
  InspectorPanel(const Ref<Scene> &context);

  virtual void SetSceneContext(const Ref<Scene> &context) override;
  Ref<Scene> GetSceneContext() { return m_Context; }

  virtual void OnImGuiRender(bool &isOpen) override;
  virtual void OnEvent(Event &e) override {}

  void UpdateEntitySelection();
  void SetAssetSelectionContext(AssetHandle handle);

  AssetHandle GetCurrentAsset() const { return m_AssetSelection; }

private:
  void DrawComponents(Entity selection, bool locked);
  void DrawAsset(const AssetHandle &handle);

  void DrawSceneAsset(const Ref<Asset> &asset, const AssetHandle &handle);
  void DrawTexture2DAsset(const Ref<Asset> &asset, const AssetHandle &handle);
  void DrawTextureAtlasAsset(const Ref<Asset> &asset, const AssetHandle &handle);
  void DrawPrefabAsset(const Ref<Asset> &asset, const AssetHandle &handle);
  void DrawFontAsset(const Ref<Asset> &asset, const AssetHandle &handle);


  template <typename T>
  void DisplayAddComponentEntry(const std::string &entryName);

  template <typename T, typename O>
  void DisplayAddComponentEntries(const std::string &entryOneName,
                                  const std::string &entryTwoName);

  void DisplayAddScriptComponent(const std::string &name);
private:
  Ref<Scene> m_Context;
  AssetHandle m_SceneToOpen = 0;
  Entity m_EntitySelection = {};
  AssetHandle m_AssetSelection = 0;
};
}
