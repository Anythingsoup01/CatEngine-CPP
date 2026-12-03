#include "cepch.h" // IWYU pragma: keep
#include "CatEngine/XR/XR.h"
#include "CatEngine/Editor/ImGui/CEImGui.h"
#include "SceneHierarchyPanel.h"

#include "CatEngine/Editor/EditorExtensions.h"

#include "CatEngine/Renderer/Mesh.h"
#include "CatEngine/Core/Application.h"

#include "CatEngine/Editor/IconManager.h"
#include "CatEngine/Editor/PanelManager.h"
#include "CatEngine/Editor/Panels/InpectorPanel.h"

#include "CatEngine/Project/Project.h"


#include "CatEngine/Packages/PackageManager.h"
#include "CatEngine/Prefab/PrefabManager.h"

#include <imgui.h>
#include <imgui_internal.h>

#include <glm/glm.hpp>
#include <glm/gtc/type_ptr.hpp>


namespace CatEngine {
// ---- Selection ----

void SceneHierarchyPanel::SelectOnly(Entity entity) {
  CE_PROFILE_FUNCTION();
  m_SelectionContext = entity;
  m_Selection.clear();
  if (entity)
    m_Selection.push_back(entity.GetUUID());
  m_RangeAnchor = entity ? entity.GetUUID() : UUID(0);
}

std::vector<UUID> SceneHierarchyPanel::GetSelection() const {
  CE_PROFILE_FUNCTION();
  std::vector<UUID> out;
  if (!m_Context)
    return out;
  for (UUID id : m_Selection)
    if (m_Context->GetEntityByUUID(id))
      out.push_back(id);
  return out;
}

std::vector<UUID> SceneHierarchyPanel::GetSelectionRoots() const {
  CE_PROFILE_FUNCTION();
  const std::vector<UUID> all = GetSelection();
  std::vector<UUID> out;
  for (UUID id : all) {
    Entity e = m_Context->GetEntityByUUID(id);
    bool ancestorSelected = false;
    for (UUID p = e.GetComponent<RelationshipComponent>().Parent; p != 0 && !ancestorSelected;) {
      ancestorSelected = std::find(all.begin(), all.end(), p) != all.end();
      Entity pe = m_Context->GetEntityByUUID(p);
      p = pe ? pe.GetComponent<RelationshipComponent>().Parent : UUID(0);
    }
    if (!ancestorSelected)
      out.push_back(id);
  }
  return out;
}

bool SceneHierarchyPanel::IsSelected(UUID id) const {
  CE_PROFILE_FUNCTION();
  return std::find(m_Selection.begin(), m_Selection.end(), id) != m_Selection.end();
}

void SceneHierarchyPanel::ToggleSelection(Entity entity) {
  CE_PROFILE_FUNCTION();
  if (!entity)
    return;
  const UUID id = entity.GetUUID();
  if (auto it = std::find(m_Selection.begin(), m_Selection.end(), id); it != m_Selection.end()) {
    m_Selection.erase(it);
    if (m_SelectionContext == entity) // the primary moves to the most recent one left
      m_SelectionContext = m_Selection.empty() ? Entity{} : m_Context->GetEntityByUUID(m_Selection.back());
  } else {
    m_Selection.push_back(id);
    m_SelectionContext = entity;
  }
  m_RangeAnchor = id;
}

void SceneHierarchyPanel::SelectRange(Entity to) {
  CE_PROFILE_FUNCTION();
  if (!to)
    return;
  auto a = std::find(m_VisibleOrder.begin(), m_VisibleOrder.end(), m_RangeAnchor);
  auto b = std::find(m_VisibleOrder.begin(), m_VisibleOrder.end(), to.GetUUID());
  if (a == m_VisibleOrder.end() || b == m_VisibleOrder.end()) {
    SelectOnly(to);
    return;
  }
  if (a > b)
    std::swap(a, b);
  m_Selection.assign(a, b + 1); // the anchor stays where it was
  m_SelectionContext = to;
}

void SceneHierarchyPanel::SetSelection(const std::vector<UUID> &ids, UUID primary) {
  CE_PROFILE_FUNCTION();
  m_Selection.clear();
  for (UUID id : ids)
    if (m_Context && m_Context->GetEntityByUUID(id))
      m_Selection.push_back(id);
  m_SelectionContext = primary && m_Context ? m_Context->GetEntityByUUID(primary) : Entity{};
  if (!m_SelectionContext && !m_Selection.empty())
    m_SelectionContext = m_Context->GetEntityByUUID(m_Selection.back());
}

SceneHierarchyPanel::SceneHierarchyPanel(const Ref<Scene> &scene) {
  CE_PROFILE_FUNCTION();
  SetSceneContext(scene);
}
void SceneHierarchyPanel::SetSceneContext(const Ref<Scene> &scene) {
  CE_PROFILE_FUNCTION();
  SelectOnly({});
  m_Context = scene;
}

void SceneHierarchyPanel::OnImGuiRender(bool &isOpen) {
  CE_PROFILE_FUNCTION();
  if (EditorExtensions::IsEditingFocused()) // a script, shader or mesh is being edited
    return;
  ImGui::Begin("Hierarchy", &isOpen);
  if (ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows)) {
    // Middle-click focuses. Not the wheel: FocusWindow closes open popups, so scrolling
    // a panel would close any combo open in it (the viewport now releases the mouse itself).
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Middle))
      ImGui::FocusWindow(ImGui::GetCurrentWindow());
  }
  ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow |
                             ImGuiTreeNodeFlags_SpanAvailWidth |
                             ImGuiTreeNodeFlags_DefaultOpen;

  auto &activeProject = Project::GetActive();
  auto assetManager = activeProject->GetEditorAssetManager();

  const Asset::MetaData &sceneMetaData = assetManager->GetMetaData(m_Context->GetAssetHandle());
  bool is_Prefab = sceneMetaData.Type == AssetType::Prefab;
  std::string projName = Project::GetConfig().Name;

  ImGui::PushStyleColor(ImGuiCol_Header, EditorTheme::Header);
  ImGui::PushStyleColor(ImGuiCol_HeaderHovered,
                        EditorTheme::HeaderHovered);
  ImGui::PushStyleColor(ImGuiCol_HeaderActive,
                        EditorTheme::HeaderActive);

  // Unsaved changes: '*' after the name (shown, not part of the ID, so the node stays open).
  const bool projectDirty = assetManager->HasUnsavedChanges();
  if (ImGui::TreeNodeEx("##Project", flags, "%s%s", projName.c_str(), projectDirty ? " *" : "")) {
    ImGui::PopStyleColor(3);

    // Collect scene handles to close after iteration finishes
    std::vector<AssetHandle> scenesToClose;

    const std::vector<AssetHandle> openedScenes =
        activeProject->GetOpenScenes();
    for (auto it = openedScenes.rbegin(); it != openedScenes.rend(); ++it) {
      AssetHandle handle = *it;
      if (handle == m_Context->GetAssetHandle())
        continue;

      const Asset::MetaData &metaData = assetManager->GetMetaData(handle);
      ImGui::PushID(static_cast<uint64_t>(handle));

      // Muted slate tint for background/inactive open scenes
      ImGui::PushStyleColor(ImGuiCol_Text, EditorTheme::TextMuted);
      ImGui::PushStyleColor(ImGuiCol_Header,
                            EditorTheme::SubHeader);
      ImGui::PushStyleColor(ImGuiCol_HeaderHovered,
                            EditorTheme::HeaderHovered);
      ImGui::PushStyleColor(ImGuiCol_HeaderActive,
                            EditorTheme::HeaderActive);

      ImGuiTreeNodeFlags openSceneFlags =
          ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_Leaf |
          ImGuiTreeNodeFlags_AllowItemOverlap | ImGuiTreeNodeFlags_FramePadding;

      ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2{6.0f, 3.0f});
      std::string label = metaData.AssetName + "##OpenedScene";
      if (ImGui::TreeNodeEx(label.c_str(), openSceneFlags, "%s%s", metaData.AssetName.c_str(),
                            assetManager->IsDirty(handle) ? " *" : "")) {
        ImGui::TreePop();
      }
      ImGui::PopStyleVar();

      if (ImGui::IsItemHovered() &&
          ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        Application::Get().OpenSceneFromHandle(handle);
      }

      // Right-aligned close button, the same size as the row's icons.
      const float closeBtnSize = ImGui::GetFrameHeight();
      const float rightEdge = ImGui::GetWindowContentRegionMax().x;
      ImGui::SameLine(rightEdge - closeBtnSize);
      if (ImGuiDraw::CloseButton("##CloseScene", closeBtnSize))
        scenesToClose.push_back(handle);
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Close scene");

      ImGui::PopStyleColor(4);
      ImGui::PopID();
    }

    for (AssetHandle closedHandle : scenesToClose) {
      activeProject->CloseScene(closedHandle);
    }

    ImGui::Spacing();

    // Active / current scene header styled more prominently like Unity's active
    // scene
    std::string sceneName = sceneMetaData.AssetName;
    if (is_Prefab) {
      sceneName += " (Prefab Scene)";
    }

    ImGuiTableFlags tableFlags = ImGuiTableFlags_NoPadInnerX |
                                 ImGuiTableFlags_BordersInnerV |
                                 ImGuiTableFlags_ScrollY;

    ImGui::PushStyleColor(ImGuiCol_Text,
                          is_Prefab ? ImVec4(0.55f, 0.78f, 1.0f, 1.0f)
                                    : ImVec4(0.93f, 0.95f, 0.98f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_Header,
                          is_Prefab ? ImVec4(0.16f, 0.27f, 0.43f, 0.90f)
                                    : ImVec4(0.22f, 0.25f, 0.31f, 0.90f));
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered,
                          is_Prefab ? ImVec4(0.20f, 0.33f, 0.52f, 1.0f)
                                    : ImVec4(0.27f, 0.31f, 0.38f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_HeaderActive,
                          is_Prefab ? ImVec4(0.18f, 0.30f, 0.48f, 1.0f)
                                    : ImVec4(0.25f, 0.29f, 0.36f, 1.0f));

    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2{6.0f, 4.0f});
    const bool sceneDirty = assetManager->IsDirty(m_Context->GetAssetHandle());
    bool sceneOpen = ImGui::TreeNodeEx((sceneMetaData.AssetName + "##ActiveScene").c_str(), flags, "%s%s", sceneName.c_str(),
                                       sceneDirty ? " *" : "");
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(4);

    if (sceneOpen) {
      const int numberOfCols = 3;
      if (ImGui::BeginTable("##SceneHierarchy-Table", numberOfCols, tableFlags,
                            ImGui::GetContentRegionAvail())) {
        ImGui::TableSetupColumn("Label");
        // Icon columns fit one row-height icon button with a little air.
        const float iconColumn = ImGui::GetFrameHeight() + 4.0f;
        ImGui::TableSetupColumn("Visibility", ImGuiTableColumnFlags_WidthFixed, iconColumn);
        ImGui::TableSetupColumn("Lock", ImGuiTableColumnFlags_WidthFixed, iconColumn);
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);

        m_VisibleOrder.clear();
        for (auto entity : m_Context->GetRootEntities()) {
          Entity e = m_Context->GetEntityByUUID(entity);
          auto &rel = e.GetComponent<RelationshipComponent>();
          if (rel.Parent == 0) {
            DrawEntityNode(e, is_Prefab);
          }
        }

        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        ImGui::Spacing();
        ImGui::Dummy(ImGui::GetContentRegionAvail());

        if (ImGui::BeginDragDropTarget()) {
          if (const ImGuiPayload *payload =
                  ImGui::AcceptDragDropPayload("SCENE_HIERARCHY_ITEM")) {
            UUID droppedEntityID = *(UUID *)payload->Data;
            // To the root: the whole selection if the dragged one is part of it.
            for (Entity dropped : ActionTargets(m_Context->GetEntityByUUID(droppedEntityID)))
              m_Context->ReparentEntity(dropped, {});
          }
          ImGui::EndDragDropTarget();
        }
        DrawContextMenu({});
        ImGui::EndTable();
      }
      ImGui::TreePop();
    }
    ImGui::TreePop();
  } else {
    ImGui::PopStyleColor(3);
  }
  ImGui::End();
}

// Viewport click selection. The first click on something selects its root; each further click
// on something inside the current selection goes exactly one level down toward it
// (Canvas -> Button -> Text). Clicking the selection itself keeps it.
void SceneHierarchyPanel::SetSelectedEntity(Entity entity) {
  CE_PROFILE_FUNCTION();
  if (!entity) {
    SelectOnly({});
    return;
  }

  // The previous selection may have been deleted since.
  const bool haveSelection = m_SelectionContext && m_Context && m_Context->GetReg().valid(m_SelectionContext);
  if (haveSelection && m_SelectionContext == entity)
    return;

  if (haveSelection && m_SelectionContext.IsParentOf(entity)) {
    // Walk up from the clicked entity to the child of the selection on its path.
    Entity step = entity;
    for (int guard = 0; guard < 256; ++guard) {
      Entity parent = m_Context->GetEntityByUUID(step.GetComponent<RelationshipComponent>().Parent);
      if (!parent || parent == m_SelectionContext)
        break;
      step = parent;
    }
    SelectOnly(step);
    return;
  }

  SelectOnly(entity.GetRootParent());
}


void SceneHierarchyPanel::DrawEntityNode(Entity entity, bool isPrefabRoot) {
  CE_PROFILE_FUNCTION();
  if (!entity || !m_Context->GetReg().valid(entity))
    return;

  ImGui::PushID(static_cast<uint64_t>(entity.GetUUID()));

  std::string name = "Unnamed Entity";
  if (entity.HasComponent<NameComponent>()) {
    name = entity.GetComponent<NameComponent>().Name;
  }

  if (isPrefabRoot) {
    name += " (Root)";
  }

  auto &relationship = entity.GetComponent<RelationshipComponent>();
  auto &stateComponent = entity.GetComponent<ObjectStateComponent>();
  const bool hasPrefabLink = entity.HasComponent<PrefabLinkComponent>() || isPrefabRoot;
  m_VisibleOrder.push_back(entity.GetUUID());
  const bool isSelected = IsSelected(entity.GetUUID());
  const bool isActiveInHierarchy = stateComponent.Active;

  const float rowHeight = ImGui::GetFrameHeight(); // follows the font, like the icon buttons

  ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow |
                             ImGuiTreeNodeFlags_SpanAvailWidth |
                             ImGuiTreeNodeFlags_FramePadding;

  if (relationship.Children.empty()) {
    flags |= ImGuiTreeNodeFlags_Leaf;
  }

  if (isSelected) {
    flags |= ImGuiTreeNodeFlags_Selected;
  }

  if (isPrefabRoot || entity.IsParentOf(m_SelectionContext)) {
    flags |= ImGuiTreeNodeFlags_DefaultOpen;
  }

  // Prefab instances in blue, inactive entities dimmed; selection uses the editor accent.
  ImVec4 textColor = hasPrefabLink ? EditorTheme::PrefabTint : EditorTheme::Text;
  if (!isActiveInHierarchy)
    textColor = hasPrefabLink ? ImVec4(EditorTheme::PrefabTint.x, EditorTheme::PrefabTint.y, EditorTheme::PrefabTint.z, 0.55f)
                              : EditorTheme::TextDisabled;

  const ImVec4 headerSelected = EditorTheme::Selection;
  const ImVec4 headerHovered = EditorTheme::HeaderHovered;
  const ImVec4 headerActive = EditorTheme::Selection;

  auto *window = ImGui::GetCurrentWindow();
  window->DC.CurrLineSize.y = rowHeight;

  ImGui::TableNextRow(0, rowHeight);

  // Label column
  ImGui::TableNextColumn();

  ImGui::PushStyleColor(ImGuiCol_Text, textColor);
  ImGui::PushStyleColor(ImGuiCol_Header, isSelected ? headerSelected : ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
  ImGui::PushStyleColor(ImGuiCol_HeaderHovered, isSelected ? headerSelected : headerHovered);
  ImGui::PushStyleColor(ImGuiCol_HeaderActive, headerActive);

  const bool shouldForceOpen = isPrefabRoot || entity.IsParentOf(m_SelectionContext);
  if (shouldForceOpen) {
    ImGui::SetNextItemOpen(true, ImGuiCond_Always);
  }

  const std::string strID = "##EntityNode";
  const bool opened = ImGui::TreeNodeEx(strID.c_str(), flags, "%s", name.c_str());

  ImGui::PopStyleColor(4);

  // Single-click selection when not dragging or toggling arrow
  if (ImGui::IsItemHovered() && ImGui::IsMouseReleased(ImGuiMouseButton_Left) && !ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
    const ImGuiIO &io = ImGui::GetIO();
    if (io.KeyCtrl)
      ToggleSelection(entity);
    else if (io.KeyShift)
      SelectRange(entity);
    else
      SelectOnly(entity);
    Ref<InspectorPanel> inspector = PanelManager::Get().GetPanel<InspectorPanel>("InspectorPanel");
    inspector->UpdateEntitySelection();
  }

  if (ImGui::BeginDragDropSource()) {
    UUID entityID = entity.GetUUID();
    ImGui::SetDragDropPayload("SCENE_HIERARCHY_ITEM", &entityID, sizeof(entityID));
    ImGui::TextUnformatted(name.c_str());
    ImGui::EndDragDropSource();
  }

  if (ImGui::BeginDragDropTarget()) {
    if (const ImGuiPayload *payload = ImGui::AcceptDragDropPayload("SCENE_HIERARCHY_ITEM")) {
      UUID droppedEntityID = *static_cast<const UUID *>(payload->Data);
      // The whole selection moves if the dragged one is part of it (not the target itself, nor
      // anything above the target: an object can't go inside its own child).
      std::vector<Entity> dropped;
      for (Entity e : ActionTargets(m_Context->GetEntityByUUID(droppedEntityID)))
        if (e != entity && !IsAncestorOf(e, entity))
          dropped.push_back(e);

      if (!dropped.empty()) {
        ImVec2 mousePos = ImGui::GetMousePos();
        ImVec2 itemRectMin = ImGui::GetItemRectMin();
        ImVec2 itemRectMax = ImGui::GetItemRectMax();
        float itemHeight = itemRectMax.y - itemRectMin.y;
        float relativeY = mousePos.y - itemRectMin.y;

        // Top 35% = Before, Bottom 35% = After, Middle 30% = Reparent (in selection order: each
        // after the one before it, so they keep their order).
        if (relativeY < itemHeight * 0.35f) {
          for (Entity e : dropped)
            m_Context->MoveEntityBefore(e, entity);
        } else if (relativeY > itemHeight * 0.65f) {
          for (auto it = dropped.rbegin(); it != dropped.rend(); ++it)
            m_Context->MoveEntityAfter(*it, entity);
        } else {
          for (Entity e : dropped)
            m_Context->ReparentEntity(e, entity);
        }
      }
    }

    ImVec2 mousePos = ImGui::GetMousePos();
    ImVec2 itemRectMin = ImGui::GetItemRectMin();
    ImVec2 itemRectMax = ImGui::GetItemRectMax();
    float itemHeight = itemRectMax.y - itemRectMin.y;
    float relativeY = mousePos.y - itemRectMin.y;

    auto *drawList = ImGui::GetWindowDrawList();
    if (relativeY < itemHeight * 0.35f) {
      drawList->AddLine(itemRectMin, ImVec2(itemRectMax.x, itemRectMin.y),
                        IM_COL32(86, 156, 255, 255), 2.0f);
    } else if (relativeY > itemHeight * 0.65f) {
      drawList->AddLine(ImVec2(itemRectMin.x, itemRectMax.y), itemRectMax,
                        IM_COL32(86, 156, 255, 255), 2.0f);
    }

    ImGui::EndDragDropTarget();
  }

  DrawContextMenu(entity);

  // Visibility column
  ImGui::TableSetColumnIndex(1);
  {
    float columnWidth = ImGui::GetColumnWidth();
    float iconSize = ImGui::GetFrameHeight();
    float cursorX = ImGui::GetCursorPosX();
    ImGui::SetCursorPosX(cursorX + (columnWidth - iconSize) * 0.5f);

    Ref<Texture2D> icon = stateComponent.SelfActive
      ? IconManager::GetIcon("AssetVisibility-Visible")
      : IconManager::GetIcon("AssetVisibility-Invisible");

    if (ImGuiDraw::IconButton("##ASSET_VISIBILITY_BUTTON", (ImTextureID)((uint64_t)(icon->GetImGuiTextureID())), iconSize)) {
      const bool active = !stateComponent.SelfActive; // (every selected one to the same state)
      for (Entity e : ActionTargets(entity))
        m_Context->SetEntityActive(e, active);
    }
  }

  // Lock column
  ImGui::TableSetColumnIndex(2);
  {
    float columnWidth = ImGui::GetColumnWidth();
    float iconSize = ImGui::GetFrameHeight();
    float cursorX = ImGui::GetCursorPosX();
    ImGui::SetCursorPosX(cursorX + (columnWidth - iconSize) * 0.5f);

    Ref<Texture2D> icon = stateComponent.Locked
      ? IconManager::GetIcon("AssetLock-Locked")
      : IconManager::GetIcon("AssetLock-Unlocked");

    if (ImGuiDraw::IconButton("##ASSET_LOCK_BUTTON", (ImTextureID)((uint64_t)(icon->GetImGuiTextureID())), iconSize)) {
      // Same path as the inspector's toggle, so children follow and the change is recorded
      // (every selected one to the same state).
      const bool locked = !stateComponent.SelfLocked;
      for (Entity e : ActionTargets(entity)) {
        m_Context->SetEntityLocked(e, locked);
        auto &state = e.GetComponent<ObjectStateComponent>();
        state.EditDirty = true;
        if (PrefabManager::TracksOverrides(e))
          state.PrefabDirty = true;
      }
      m_Context->MarkDirty();
    }
  }

  if (opened) {
    for (auto childUUID : relationship.Children) {
      Entity childEntity = m_Context->GetEntityByUUID(childUUID);
      if (childEntity) {
        DrawEntityNode(childEntity);
      }
    }
    ImGui::TreePop();
  }

  ImGui::PopID();
}

void SceneHierarchyPanel::DrawContextMenu(Entity hoveredEntity) {
  CE_PROFILE_FUNCTION();
  UUID parent = 0;
  if (hoveredEntity) {
    auto &rc = hoveredEntity.GetComponent<RelationshipComponent>();
    parent = rc.Parent;
  }
  // A prefab has exactly one root and only that root is saved, so anything created at the top
  // level of an open prefab (blank space, or beside the root itself) goes under the root.
  if (parent == 0 && m_Context->IsPrefabScene() && !m_Context->GetRootEntities().empty())
    parent = m_Context->GetRootEntities()[0];

  ImGuiPopupFlags flags = ImGuiPopupFlags_MouseButtonRight;

  bool opened = false;
  if (hoveredEntity) {
    opened = ImGui::BeginPopupContextItem(nullptr, flags);
  } else {
    flags |= ImGuiPopupFlags_NoOpenOverItems;
    opened = ImGui::BeginPopupContextWindow(nullptr, flags);
  }

  if (!opened)
    return;

  if (hoveredEntity) {
    if (ImGui::MenuItem("Create Empty Child")) {
      const auto &entity = m_Context->CreateEntity("GameObject", hoveredEntity.GetUUID());
      auto &newEntityRC = entity.GetComponent<RelationshipComponent>();
      auto &hoveredEntityRC =
          hoveredEntity.GetComponent<RelationshipComponent>();
      hoveredEntityRC.Children.push_back(entity.GetUUID());
      newEntityRC.Parent = hoveredEntity.GetUUID();
      SelectOnly(entity);
      Ref<InspectorPanel> inspector = PanelManager::Get().GetPanel<InspectorPanel>("InspectorPanel");
      inspector->UpdateEntitySelection();
      ImGui::CloseCurrentPopup();
    }
// TODO:
#if 0
    if (ImGui::MenuItem("Create Empty Parent")) {
      const auto &entity = m_Context->CreateEntity("GameObject", parent);
      auto &newEntityRC = entity.GetComponent<RelationshipComponent>();
      auto &hoveredEntityRC = hoveredEntity.GetComponent<RelationshipComponent>();
      newEntityRC.Children.push_back(hoveredEntity.GetUUID());
      hoveredEntityRC.Parent = entity.GetUUID();

      if (parent) {
        auto parentEntity = m_Context->GetEntityByUUID(parent);
        auto &parentRC = parentEntity.GetComponent<RelationshipComponent>();

        for (auto it = parentRC.Children.begin(); it != parentRC.Children.end(); it++) {
          if (*it == hoveredEntity.GetUUID()) {
            parentRC.Children.erase(it);
            break;
          }
        }

        parentRC.Children.push_back(entity.GetUUID());
      }
      m_Context->RegisterParents();
      Ref<InspectorPanel> inspector = PanelManager::Get().GetPanel<InspectorPanel>("InspectorPanel");
      inspector->SetEntitySelectionContext(entity);
      ImGui::CloseCurrentPopup();
    }
#endif
  }

  ImGui::Separator();
  DrawCreateMenuItems(parent);
  ImGui::Separator();

  if (hoveredEntity) {
    if (ImGui::MenuItem(ActionTargets(hoveredEntity).size() > 1 ? "Delete Selected" : "Delete")) {
      // The whole selection if it's part of it. (Unlinked from its parent by the deletion
      // itself; doing it here too left it outside the hierarchy for a frame.)
      for (Entity e : ActionTargets(hoveredEntity))
        m_Context->DeleteEntity(e);
      SelectOnly({});
      Ref<InspectorPanel> inspector = PanelManager::Get().GetPanel<InspectorPanel>("InspectorPanel");
      inspector->UpdateEntitySelection();
    }
  }
  ImGui::EndPopup();
}

// What an action on `entity` applies to: the whole selection (its roots: a selected child goes
// with its selected parent) when `entity` is part of a multi-selection, else just `entity`.
std::vector<Entity> SceneHierarchyPanel::ActionTargets(Entity entity) const {
  if (!entity)
    return {};
  if (!IsSelected(entity.GetUUID()) || m_Selection.size() < 2)
    return {entity};
  std::vector<Entity> targets;
  for (UUID id : GetSelectionRoots())
    if (Entity e = m_Context->GetEntityByUUID(id))
      targets.push_back(e);
  return targets.empty() ? std::vector<Entity>{entity} : targets;
}

// `ancestor` is somewhere above `entity`.
bool SceneHierarchyPanel::IsAncestorOf(Entity ancestor, Entity entity) const {
  for (Entity e = m_Context->GetEntityByUUID(entity.GetComponent<RelationshipComponent>().Parent); e;
       e = m_Context->GetEntityByUUID(e.GetComponent<RelationshipComponent>().Parent))
    if (e == ancestor)
      return true;
  return false;
}

// ---- Creating objects (shared by this panel's context menu and the editor's GameObject menu) ----

UUID SceneHierarchyPanel::DefaultCreateParent() const {
  CE_PROFILE_FUNCTION();
  // A prefab has exactly one root, and only it is saved: new objects go under it.
  if (m_Context && m_Context->IsPrefabScene() && !m_Context->GetRootEntities().empty())
    return m_Context->GetRootEntities()[0];
  return 0;
}

// Links a new entity under `parent` (if the creating call didn't), then selects it.
void SceneHierarchyPanel::FinishCreate(Entity entity, UUID parent) {
  CE_PROFILE_FUNCTION();
  if (!entity)
    return;
  if (parent) {
    Entity parentEntity = m_Context->GetEntityByUUID(parent);
    if (parentEntity) {
      entity.GetComponent<RelationshipComponent>().Parent = parent;
      auto &children = parentEntity.GetComponent<RelationshipComponent>().Children;
      if (std::find(children.begin(), children.end(), entity.GetUUID()) == children.end())
        children.push_back(entity.GetUUID());
      // A root-created entity was listed as a root; it isn't one any more.
      auto &roots = m_Context->GetRootEntities();
      roots.erase(std::remove(roots.begin(), roots.end(), entity.GetUUID()), roots.end());
    }
  }
  // Placed where the scene view is looking (UI elements lay themselves out in their canvas).
  if (s_SpawnPoint && !entity.HasComponent<RectTransformComponent>() && !entity.HasComponent<CanvasComponent>()) {
    glm::mat4 parentWorld(1.0f);
    if (Entity p = m_Context->GetEntityByUUID(entity.GetComponent<RelationshipComponent>().Parent))
      parentWorld = p.GetWorldTransform();
    entity.GetComponent<TransformComponent>().LocalPosition = glm::vec3(glm::inverse(parentWorld) * glm::vec4(s_SpawnPoint(), 1.0f));
  }
  SelectOnly(entity);
  if (auto inspector = PanelManager::Get().GetPanel<InspectorPanel>("InspectorPanel"))
    inspector->UpdateEntitySelection();
}

Entity SceneHierarchyPanel::CreateEmpty(UUID parent) {
  CE_PROFILE_FUNCTION();
  Entity e = m_Context->CreateEntity("GameObject", parent);
  FinishCreate(e, parent);
  return e;
}

void SceneHierarchyPanel::DrawCreateMenuItems(UUID parent) {
  CE_PROFILE_FUNCTION();
  if (!m_Context)
    return;
  auto make = [&](const char *name, auto &&withComponents) {
    Entity e = m_Context->CreateEntity(name, parent);
    withComponents(e);
    FinishCreate(e, parent);
  };

  if (ImGui::MenuItem("Create Empty"))
    CreateEmpty(parent);

  if (ImGui::BeginMenu("2D")) {
    if (ImGui::MenuItem("Sprite"))
      make("Sprite", [](Entity e) { e.AddComponent<SpriteRendererComponent>(); });
    if (ImGui::MenuItem("Circle"))
      make("Circle", [](Entity e) { e.AddComponent<CircleRendererComponent>(); });
    ImGui::Separator();
    if (ImGui::MenuItem("Rigid Box"))
      make("Rigid Box", [](Entity e) {
        e.AddComponent<SpriteRendererComponent>();
        e.AddComponent<Rigidbody2DComponent>();
        e.AddComponent<BoxCollider2DComponent>();
      });
    if (ImGui::MenuItem("Rigid Circle"))
      make("Rigid Circle", [](Entity e) {
        e.AddComponent<CircleRendererComponent>();
        e.AddComponent<Rigidbody2DComponent>();
        e.AddComponent<CircleCollider2DComponent>();
      });
    ImGui::EndMenu();
  }

  if (ImGui::BeginMenu("3D")) {
    for (int p = 1; p < (int)MeshPrimitive::Count; ++p) {
      const char *name = MeshLibrary::GetPrimitiveName((MeshPrimitive)p);
      if (ImGui::MenuItem(name))
        make(name, [p](Entity e) {
          e.AddComponent<MeshRendererComponent>(MeshLibrary::GetPrimitiveHandle((MeshPrimitive)p));
        });
    }
    ImGui::Separator();
    if (ImGui::MenuItem("Directional Light"))
      make("Directional Light", [](Entity e) {
        e.AddComponent<DirectionalLightComponent>();
        // Down and across, so lit faces and their sides differ.
        e.GetComponent<TransformComponent>().LocalRotation = glm::radians(glm::vec3(-50.0f, -30.0f, 0.0f));
      });
    if (ImGui::MenuItem("Point Light"))
      make("Point Light", [](Entity e) { e.AddComponent<PointLightComponent>(); });
    if (ImGui::MenuItem("Spot Light"))
      make("Spot Light", [](Entity e) {
        e.AddComponent<SpotLightComponent>();
        e.GetComponent<TransformComponent>().LocalRotation = glm::radians(glm::vec3(-90.0f, 0.0f, 0.0f)); // (down)
      });
    ImGui::EndMenu();
  }

  if (ImGui::BeginMenu("UI")) {
    if (ImGui::MenuItem("Canvas"))     FinishCreate(m_Context->CreateCanvas("Canvas", parent), parent);
    ImGui::Separator();
    if (ImGui::MenuItem("Panel"))      FinishCreate(m_Context->CreatePanel(parent), 0);
    if (ImGui::MenuItem("Text"))       FinishCreate(m_Context->CreateText(parent), 0);
    if (ImGui::MenuItem("Button"))     FinishCreate(m_Context->CreateButton(parent), 0);
    if (ImGui::MenuItem("Slider"))     FinishCreate(m_Context->CreateSlider(parent), 0);
    if (ImGui::MenuItem("Dropdown"))   FinishCreate(m_Context->CreateDropdown(parent), 0);
    if (ImGui::MenuItem("Input Text")) FinishCreate(m_Context->CreateInputText(parent), 0);
    if (ImGui::MenuItem("Grid Layout")) FinishCreate(m_Context->CreateGridLayout(parent), 0);
    ImGui::EndMenu();
  }

  if (ImGui::MenuItem("Camera"))
    make("Camera", [](Entity e) { e.AddComponent<CameraComponent>().Primary = false; });

  if (ImGui::BeginMenu("XR")) {
    if (ImGui::MenuItem("XR Rig"))
      FinishCreate(XR::CreateRig(*m_Context, parent), parent);
    ImGui::EndMenu();
  }

  // What installed packages add ("XR/XR Rig": an XR menu with an XR Rig item), placing a prefab.
  // (Read once each time the menu opens.)
  static std::vector<PackageManager::CreateMenuEntry> s_PackageItems;
  if (ImGui::IsWindowAppearing())
    s_PackageItems = PackageManager::GetCreateMenu();
  if (!s_PackageItems.empty())
    ImGui::Separator();
  for (const auto &item : s_PackageItems) {
    std::vector<std::string> parts;
    for (size_t start = 0;;) {
      const size_t slash = item.Menu.find('/', start);
      parts.push_back(item.Menu.substr(start, slash - start));
      if (slash == std::string::npos)
        break;
      start = slash + 1;
    }
    int opened = 0;
    while (opened + 1 < (int)parts.size() && ImGui::BeginMenu(parts[opened].c_str()))
      ++opened;
    if (opened + 1 == (int)parts.size()) {
      if (ImGui::MenuItem(parts.back().c_str(), nullptr, false, item.Prefab != 0)) {
        if (Entity e = m_Context->InstantiatePrefab(item.Prefab, parent)) {
          // A UI element goes into a canvas (the first, or a new one) and gets the Event
          // System that gives it the pointer, as the built-in UI items do.
          UUID where = parent;
          if (e.HasComponent<RectTransformComponent>() && !e.HasComponent<CanvasComponent>()) {
            if (!m_Context->IsUnderCanvas(e)) {
              Entity canvas = m_Context->FindOrCreateCanvas();
              m_Context->ReparentEntity(e, canvas);
              where = canvas.GetUUID();
            }
            if (!m_Context->IsPrefabScene())
              m_Context->EnsureEventSystem();
          }
          FinishCreate(e, where);
        }
      }
      if (item.Prefab == 0 && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("%s: its prefab isn't imported yet", item.Package.c_str());
    }
    for (int i = 0; i < opened; ++i)
      ImGui::EndMenu();
  }
}

} // namespace CatEngine
