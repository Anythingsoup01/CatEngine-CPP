#pragma once

#include "CatEngine/AssetManager/Asset.h"
#include "CatEngine/Editor/EditorPanel.h"

#include "CatEngine/Scene/Entity.h"
#include "CatEngine/Scene/Scene.h"

namespace CatEngine {

class InspectorPanel : public EditorPanel {
public:
  InspectorPanel();
  InspectorPanel(const Ref<Scene> &context);
  ~InspectorPanel();

  // Extra inspectors (Window > New Inspector) have their own window name and can be closed.
  void SetWindowName(const std::string &name, bool closable);

  virtual void SetSceneContext(const Ref<Scene> &context) override;
  Ref<Scene> GetSceneContext() { return m_Context; }

  virtual void OnImGuiRender(bool &isOpen) override;
  virtual void OnEvent(Event &e) override {}

  // Show the selection / an asset: in every inspector that isn't locked (called on any of them).
  void UpdateEntitySelection();
  void SetAssetSelectionContext(AssetHandle handle);

  AssetHandle GetCurrentAsset() const { return m_AssetSelection; }

  // The lock (and what it's locked to) and the debug view.
  void SaveState(YAML::Emitter &out) const override;
  void LoadState(const YAML::Node &state) override;

private:
  void DrawComponents(Entity selection, bool locked);
  void DrawAsset(const AssetHandle &handle);

  void DrawSceneAsset(const Ref<Asset> &asset, const AssetHandle &handle);
  void DrawTexture2DAsset(const Ref<Asset> &asset, const AssetHandle &handle);
  void DrawTextureAtlasAsset(const Ref<Asset> &asset, const AssetHandle &handle);
  void DrawPrefabAsset(const Ref<Asset> &asset, const AssetHandle &handle);
  void DrawFontAsset(const Ref<Asset> &asset, const AssetHandle &handle);
  // (InspectorAssets3D.cpp)
  void DrawMaterialAsset(const Ref<Asset> &asset, const AssetHandle &handle);
  void DrawMeshAsset(const Ref<Asset> &asset, const AssetHandle &handle);


  template <typename T>
  void DisplayAddComponentEntry(const std::string &entryName);

  template <typename T, typename O>
  void DisplayAddComponentEntries(const std::string &entryOneName,
                                  const std::string &entryTwoName);

  void DisplayAddScriptComponent(const std::string &name);

  // The Add Component popup: a search box over every component and script class that can be
  // added to the selection (Enter adds the top match).
  void DrawAddComponentPopup(bool isUI, bool hasWorld2D);
  void AddScriptByClass(const std::string &className);

  void ShowSelection();                 // this inspector only
  void ShowAsset(AssetHandle handle);   // this inspector only
  void DrawHeaderButtons();             // D (debug view) and the lock, top right
  void DrawDebugInfo(Entity entity);    // engine internals + scripts' private fields
private:
  Ref<Scene> m_Context;
  AssetHandle m_SceneToOpen = 0;
  Entity m_EntitySelection = {};
  AssetHandle m_AssetSelection = 0;
  std::string m_AddComponentSearch;
  bool m_AddComponentFocus = false; // focus the search box on the frame the popup opens

  std::string m_WindowName = "Inspector";
  bool m_Closable = false;
  // Locked: keeps showing this entity/asset whatever gets selected (by ID: it may be deleted, or
  // the scene changed, and the inspector shows that instead of something else).
  bool m_ViewLocked = false;
  UUID m_LockedEntity = 0;
  bool m_DebugView = false; // private script fields and engine internals

  static inline std::vector<InspectorPanel *> s_Inspectors;

  static inline bool s_ShowForAsset = false; // (shown over an editor: an asset was just picked)
};
}
