#pragma once

#include "CatEngine/Editor/EditorPanel.h"

#include "CatEngine/Scene/Entity.h"
#include "CatEngine/Scene/Scene.h"

namespace CatEngine {

class SceneHierarchyPanel : public EditorPanel {
public:
  SceneHierarchyPanel() = default;
  SceneHierarchyPanel(const Ref<Scene> &context);

  virtual void SetSceneContext(const Ref<Scene> &context) override;
  Ref<Scene> GetSceneContext() { return m_Context; }

  virtual void OnImGuiRender(bool &isOpen) override;
  virtual void OnEvent(Event &e) override {}

  // The primary selection: what the Inspector shows and gizmos attach to.
  Entity GetSelectedEntity() const { return m_SelectionContext; }
  // Selects exactly this entity (no click drill-down), e.g. after undo recreated it.
  void SelectEntityDirect(Entity entity) { SelectOnly(entity); }
  void SetSelectedEntity(Entity entity = {});

  // ---- Multi-selection: every selected entity, the primary included ----
  std::vector<UUID> GetSelection() const;     // those that still exist
  // Only the selected entities that have no selected ancestor (what delete/duplicate act on).
  std::vector<UUID> GetSelectionRoots() const;
  bool IsSelected(UUID id) const;
  void ToggleSelection(Entity entity);        // Ctrl+click
  void SelectRange(Entity to);                // Shift+click, in the order rows are shown
  void SetSelection(const std::vector<UUID> &ids, UUID primary);
  void SelectOnly(Entity entity);
  std::vector<Entity> ActionTargets(Entity entity) const;   // the selection, if `entity` is in it
  bool IsAncestorOf(Entity ancestor, Entity entity) const;

  // The create items (Empty, 2D, UI, Camera), shared with the editor's GameObject menu.
  void DrawCreateMenuItems(UUID parent);
  Entity CreateEmpty(UUID parent);
  UUID DefaultCreateParent() const; // the prefab root in the Prefab View, else none

  // Where new (non-UI) objects are placed, in world space. Set by the editor: the point the
  // scene view looks at. Unset = the parent's origin.
  static inline std::function<glm::vec3()> s_SpawnPoint;
private:
  void FinishCreate(Entity entity, UUID parent);
  void DrawEntityNode(Entity entity, bool isPrefabRoot = false);

  void DrawContextMenu(Entity parent);
private:
  Ref<Scene> m_Context;
  Entity m_SelectionContext;
  std::vector<UUID> m_Selection;
  std::vector<UUID> m_VisibleOrder; // rows as drawn this frame, for Shift+click ranges
  UUID m_RangeAnchor = 0;
  Entity m_PreviousSelection;
};

} // namespace CatEngine
