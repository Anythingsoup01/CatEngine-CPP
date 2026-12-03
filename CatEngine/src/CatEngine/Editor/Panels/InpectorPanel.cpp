#include "cepch.h" // IWYU pragma: keep
#include "InpectorPanel.h"
#include "CatEngine/Physics/Physics.h"

#include "AtlasEditorPanel.h"
#include "CatEngine/AssetManager/Assets/Shader/ShaderAsset.h"
#include "CatEngine/Editor/EditorExtensions.h"
#include "DebugComponents.h"
#include "DrawComponents.h"
#include "SceneHierarchyPanel.h"

#include "CatEngine/AssetManager/AssetManager.h"
#include "CatEngine/AssetManager/Assets/Fonts/Fonts.h"
#include "CatEngine/AssetManager/Assets/TextureAtlas/TextureAtlas.h"
#include "CatEngine/AssetManager/Assets/TextureAtlas/AtlasSerializer.h"
#include "CatEngine/Core/Application.h"
#include "CatEngine/Editor/ImGui/CEImGui.h"
#include "CatEngine/Editor/PanelManager.h"
#include "CatEngine/Prefab/Prefab.h"
#include "CatEngine/Prefab/PrefabManager.h"
#include "CatEngine/Scene/SceneSnapshot.h"
#include "CatEngine/Core/Hash.h"
#include "CatEngine/Core/Formatter.h"
#include "CatEngine/Scripting/ScriptEngine.h"
#include "CatEngine/Project/Project.h"
#include "CatEngine/Renderer/Texture.h"
#include "CatEngine/Editor/IconManager.h"

#include <imgui.h>
#include <imgui_internal.h>
#include <misc/cpp/imgui_stdlib.h>

namespace CatEngine {

// Texture2D handle field: shows the asset name, accepts dragged assets, has a clear button.
static bool DrawTextureHandleField(const char *label, AssetHandle &handle) {
  CE_PROFILE_FUNCTION();
  auto am = Project::GetActive()->GetEditorAssetManager();

  bool changed = false;
  std::string text = "None";
  UUID texture = 0;
  if (handle != 0) {
    if (am->IsAssetHandleValid(handle)) {
      const auto &md = am->GetMetaData(handle);
      text = md.AssetName.empty() ? md.SourceFilePath.stem().string() : md.AssetName;
      texture = md.RootTexture;
    } else {
      text = "(missing)";
    }
  }

  ImGui::PushID(label);
  ImGui::BeginGroup();
  ImGuiDraw::PropertyLabel(label);

  const bool hasClear = handle != 0; // (one is set: it can be cleared)
  const float clearW = hasClear ? (ImGui::GetFrameHeight() + 4.0f) : 0.0f;
  const float fieldW = glm::max<float>(80.0f, ImGui::GetContentRegionAvail().x - clearW);

  ImGui::PushStyleColor(ImGuiCol_Button, EditorTheme::Field);
  ImGui::PushStyleColor(ImGuiCol_ButtonHovered, EditorTheme::FieldHovered);
  ImGui::PushStyleColor(ImGuiCol_ButtonActive, EditorTheme::FieldActive);
  ImGui::Button((text + "##Slot").c_str(), ImVec2(fieldW, 0.0f));
  ImGui::PopStyleColor(3);

  if (ImGui::BeginDragDropTarget()) {
    if (const ImGuiPayload *payload = ImGui::AcceptDragDropPayload("ASSET_BROWSER_ITEM")) {
      const char *raw = static_cast<const char *>(payload->Data);
      size_t len = static_cast<size_t>(payload->DataSize);
      if (len > 0 && raw[len - 1] == '\0')
        --len;

      std::string_view sv(raw, len);
      unsigned long parsed = 0;
      auto [ptr, ec] = std::from_chars(sv.data(), sv.data() + sv.size(), parsed);
      if (ec == std::errc() && ptr == sv.data() + sv.size()) {
        const AssetHandle dropped = parsed;
        if (am->IsAssetHandleValid(dropped) && am->GetAssetType(dropped) == AssetType::Texture2D) {
          handle = dropped;
          changed = true;
        }
      }
    }
    ImGui::EndDragDropTarget();
  }

  if (hasClear) {
    ImGui::SameLine(0.0f, 4.0f);
    if (ImGui::Button("x##Clear", ImVec2(ImGui::GetFrameHeight(), 0.0f))) {
      texture = 0;
      changed = true;
    }
  }
  ImGui::EndGroup();
  ImGui::PopID();
  return changed;
}

template <typename T>
T &EnsureComponent(Entity e) {
  CE_PROFILE_FUNCTION();
  return e.HasComponent<T>() ? e.GetComponent<T>() : e.AddComponent<T>();
}

// Existing RectTransforms are never touched. A new one optionally starts out
// stretched to fill its parent, like the Create UI menu items do.
RectTransformComponent &EnsureRectTransform(Entity e, bool stretch) {
  CE_PROFILE_FUNCTION();
  if (e.HasComponent<RectTransformComponent>())
    return e.GetComponent<RectTransformComponent>();

  e.GetScene()->EnsureEventSystem();

  auto &rt = e.AddComponent<RectTransformComponent>();
  if (stretch) {
    rt.ApplyAnchorPreset(UIAnchorPreset::StretchAll);
    rt.Size = {0.0f, 0.0f};
  }
  return rt;
}

// Adds T plus everything it needs to work.
template <typename T>
void AddComponentWithDependencies(Entity e) {
  CE_PROFILE_FUNCTION();
  if constexpr (std::is_same_v<T, CanvasComponent> ||
                std::is_same_v<T, CanvasGroupComponent> ||
                std::is_same_v<T, GridLayoutComponent> ||
                std::is_same_v<T, PanelComponent>) {
    EnsureRectTransform(e, /*stretch*/ true);
  } else if constexpr (std::is_same_v<T, ButtonVisualComponent>) {
    EnsureRectTransform(e, false);
    EnsureComponent<SelectableComponent>(e); // a button that can't be hovered or clicked is useless
  } else if constexpr (std::is_same_v<T, SelectableComponent> ||
                       std::is_same_v<T, TextComponent>) {
    EnsureRectTransform(e, false);
  } else if constexpr (std::is_same_v<T, SliderComponent> ||
                       std::is_same_v<T, DropdownComponent> ||
                       std::is_same_v<T, InputTextComponent>) {
    EnsureRectTransform(e, false);
    EnsureComponent<SelectableComponent>(e); // focus, tinting and keyboard input come from it
  } else if constexpr (std::is_same_v<T, BoxCollider2DComponent> ||
                       std::is_same_v<T, CircleCollider2DComponent>) {
    EnsureComponent<Rigidbody2DComponent>(e); // colliders need a body to exist in the simulation
  } else if constexpr (std::is_base_of_v<Collider3DMaterial, T>) {
    EnsureComponent<Rigidbody3DComponent>(e);
  }

  EnsureComponent<T>(e);
}

InspectorPanel::InspectorPanel() { CE_PROFILE_FUNCTION(); s_Inspectors.push_back(this); }

InspectorPanel::InspectorPanel(const Ref<Scene> &context) : m_Context(context) { CE_PROFILE_FUNCTION(); s_Inspectors.push_back(this); }

InspectorPanel::~InspectorPanel() {
  CE_PROFILE_FUNCTION();
  s_Inspectors.erase(std::remove(s_Inspectors.begin(), s_Inspectors.end(), this), s_Inspectors.end());
}

void InspectorPanel::SetWindowName(const std::string &name, bool closable) {
  CE_PROFILE_FUNCTION();
  m_WindowName = name;
  m_Closable = closable;
}

void InspectorPanel::SaveState(YAML::Emitter &out) const {
  CE_PROFILE_FUNCTION();
  out << YAML::Key << "Locked" << YAML::Value << m_ViewLocked;
  out << YAML::Key << "LockedEntity" << YAML::Value << (m_ViewLocked ? m_LockedEntity : UUID(0));
  out << YAML::Key << "LockedAsset" << YAML::Value << (m_ViewLocked ? m_AssetSelection : AssetHandle(0));
  out << YAML::Key << "DebugView" << YAML::Value << m_DebugView;
}

void InspectorPanel::LoadState(const YAML::Node &state) {
  CE_PROFILE_FUNCTION();
  m_DebugView = state["DebugView"].as<bool>(false);
  m_ViewLocked = state["Locked"].as<bool>(false);
  m_LockedEntity = m_ViewLocked ? state["LockedEntity"].as<UUID>(UUID(0)) : UUID(0);
  // The entity is found once a scene is set (SetSceneContext); the asset is checked as it's drawn.
  m_AssetSelection = m_ViewLocked ? state["LockedAsset"].as<AssetHandle>(AssetHandle(0)) : AssetHandle(0);
}

void InspectorPanel::SetSceneContext(const Ref<Scene> &context) {
  CE_PROFILE_FUNCTION();
  m_EntitySelection = {};
  m_Context = context;
  // A locked inspector looks for its entity in the new scene (shown as missing if it isn't there).
  if (m_ViewLocked && m_LockedEntity && m_Context)
    m_EntitySelection = m_Context->GetEntityByUUID(m_LockedEntity);
}

void InspectorPanel::OnImGuiRender(bool &isOpen) {
  CE_PROFILE_FUNCTION();
  // A script, shader or mesh is being edited: out of the way (not closed: it's back, where it
  // was, when that editor's tab isn't showing). An asset picked in the Assets panel meanwhile
  // brings it back (for its Edit button), until the editor has the keyboard again.
  if (EditorExtensions::IsEditingFocused()) {
    if (s_ShowForAsset && EditorExtensions::IsKeyboardCaptured())
      s_ShowForAsset = false;
    if (!s_ShowForAsset)
      return;
  } else {
    s_ShowForAsset = false;
  }
  const bool visible = ImGui::Begin(m_WindowName.c_str(), m_Closable ? &isOpen : nullptr);
  if (!visible) {
    ImGui::End();
    return;
  }
  DrawHeaderButtons();
  // Locked on an entity: by ID every frame, so a deleted one shows as gone instead of crashing.
  if (m_ViewLocked && m_LockedEntity) {
    m_EntitySelection = m_Context ? m_Context->GetEntityByUUID(m_LockedEntity) : Entity{};
    if (!m_EntitySelection) {
      ImGui::TextDisabled("The locked entity isn't in this scene (deleted, or another scene is open).");
      ImGui::TextDisabled("Unlock to follow the selection again.");
    }
  }
  if (ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows)) {
    // Middle-click focuses. Not the wheel: FocusWindow closes open popups, so scrolling
    // a panel would close any combo open in it (the viewport now releases the mouse itself).
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Middle))
      ImGui::FocusWindow(ImGui::GetCurrentWindow());
  }
  if (m_EntitySelection || m_AssetSelection) {
    ImVec2 contentRegionAvailable = ImGui::GetContentRegionAvail();
    const ImGuiTreeNodeFlags treeNodeFlags =
        ImGuiTreeNodeFlags_Framed | ImGuiTreeNodeFlags_SpanAvailWidth |
        ImGuiTreeNodeFlags_AllowItemOverlap | ImGuiTreeNodeFlags_FramePadding;

    if (m_EntitySelection) {
      auto &stateComponent = m_EntitySelection.GetComponent<ObjectStateComponent>();
      // Read once: clicking the lock below changes Locked mid-frame, and re-reading it for the
      // EndDisabled unbalanced ImGui's disabled stack.
      const bool locked = stateComponent.Locked;
      if (locked) {
        ImGui::BeginDisabled();
      }

      // Several selected: edit the primary, and copy each changed field to the others that
      // have the same component (other fields are left as they are), like Unity.
      std::vector<UUID> others;
      if (auto hierarchy = m_ViewLocked ? nullptr : PanelManager::Get().GetPanel<SceneHierarchyPanel>("SceneHierarchyPanel"))
        for (UUID id : hierarchy->GetSelection())
          if (id != m_EntitySelection.GetUUID())
            others.push_back(id);
      std::string before;
      if (!others.empty()) {
        ImGui::PushStyleColor(ImGuiCol_Text, EditorTheme::PrefabTint);
        ImGui::TextWrapped("Editing %zu entities. Changes apply to every one that has the component.", others.size() + 1);
        ImGui::PopStyleColor();
        ImGui::Spacing();
        before = SceneSnapshot::Capture(m_EntitySelection);
      }

      // Debug view: the internals of each component instead of its editor (read-only).
      if (m_DebugView) {
        DrawDebugInfo(m_EntitySelection);
        DrawDebugComponents(m_EntitySelection, m_Context);
      } else {
        DrawComponents(m_EntitySelection, locked);
      }

      if (!m_DebugView && !others.empty() && m_Context->GetEntityByUUID(m_EntitySelection.GetUUID()))
        SceneSnapshot::PropagateEdits(m_Context, before, SceneSnapshot::Capture(m_EntitySelection), others);


      const bool isUI = m_EntitySelection.HasComponent<RectTransformComponent>();
      const bool hasWorld2D =
        m_EntitySelection.HasComponent<CameraComponent>() ||
        m_EntitySelection.HasComponent<SpriteRendererComponent>() ||
        m_EntitySelection.HasComponent<CircleRendererComponent>() ||
        m_EntitySelection.HasComponent<MeshRendererComponent>() ||
        m_EntitySelection.HasComponent<DirectionalLightComponent>() ||
        m_EntitySelection.HasComponent<PointLightComponent>() ||
        m_EntitySelection.HasComponent<SpotLightComponent>() ||
        m_EntitySelection.HasComponent<Rigidbody2DComponent>() ||
        m_EntitySelection.HasComponent<BoxCollider2DComponent>() ||
        m_EntitySelection.HasComponent<CircleCollider2DComponent>() ||
        m_EntitySelection.HasComponent<Rigidbody3DComponent>();

      float lineHeight =
        GImGui->Font->LegacySize + GImGui->Style.FramePadding.y * 2.0f;

      float buttonSize = contentRegionAvailable.x / 2.f;
      ImGui::SetCursorPosX(buttonSize - (buttonSize / 2.f));
      if (!m_DebugView && ImGui::Button("Add Component",
                        ImVec2{contentRegionAvailable.x / 2.f, lineHeight})) {
        ImGui::OpenPopup("AddComponent");
        m_AddComponentSearch.clear();
        m_AddComponentFocus = true;
      }

      ImGui::SetNextWindowSize(ImVec2(std::max(contentRegionAvailable.x / 2.f, 260.0f), 0.0f));
      if (ImGui::BeginPopup("AddComponent")) {
        DrawAddComponentPopup(isUI, hasWorld2D);
        ImGui::EndPopup();
      }

      if (locked) {
        ImGui::EndDisabled();
      }

    } else if (m_AssetSelection) {
      DrawAsset(m_AssetSelection);
    }

    ImGui::SetCursorPosX(ImGui::GetCursorPosX() +
                         (((float)contentRegionAvailable.x -
                           ((float)contentRegionAvailable.x / 2.f)) *
                          .5f));

    ImGui::Dummy(ImVec2{ImGui::GetContentRegionAvail().x, 10});
  }
  ImGui::End();
}

void InspectorPanel::UpdateEntitySelection() {
  CE_PROFILE_FUNCTION();
  for (InspectorPanel *inspector : s_Inspectors)
    if (!inspector->m_ViewLocked)
      inspector->ShowSelection();
}

void InspectorPanel::ShowSelection() {
  CE_PROFILE_FUNCTION();
  auto sceneHierarchy = PanelManager::Get().GetPanel<SceneHierarchyPanel>("SceneHierarchyPanel");
  m_EntitySelection = sceneHierarchy->GetSelectedEntity();
  m_AssetSelection = 0;
}

void InspectorPanel::SetAssetSelectionContext(AssetHandle handle) {
  CE_PROFILE_FUNCTION();
  s_ShowForAsset = handle != 0;
  // The asset is what's selected now: the Hierarchy lets go of its entities (it kept showing
  // them selected, with their gizmo, while the Inspector showed the asset).
  if (auto hierarchy = PanelManager::Get().GetPanel<SceneHierarchyPanel>("SceneHierarchyPanel"))
    hierarchy->SetSelectedEntity({});
  for (InspectorPanel *inspector : s_Inspectors)
    if (!inspector->m_ViewLocked)
      inspector->ShowAsset(handle);
}

void InspectorPanel::ShowAsset(AssetHandle handle) {
  CE_PROFILE_FUNCTION();
  m_EntitySelection = {};
  m_AssetSelection = handle;
}

void InspectorPanel::DrawHeaderButtons() {
  CE_PROFILE_FUNCTION();
  // Top right, over the window's first line: [D] [lock].
  const float size = ImGui::GetFrameHeight();
  const float spacing = ImGui::GetStyle().ItemSpacing.x;
  const ImVec2 backup = ImGui::GetCursorPos();
  ImGui::SetCursorPos(ImVec2(ImGui::GetWindowContentRegionMax().x - size * 2.0f - spacing, backup.y));

  ImGui::PushStyleColor(ImGuiCol_Button, m_DebugView ? EditorTheme::Selection : ImVec4(0, 0, 0, 0));
  if (ImGui::Button("D", ImVec2(size, size)))
    m_DebugView = !m_DebugView;
  ImGui::PopStyleColor();
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip(m_DebugView ? "Debug view (click for the editors)" : "Debug view: each component's internals");

  ImGui::SameLine(0.0f, spacing);
  Ref<Texture2D> icon = IconManager::GetIcon(m_ViewLocked ? "AssetLock-Locked" : "AssetLock-Unlocked");
  bool toggled = false;
  if (icon)
    toggled = ImGuiDraw::IconButton("##InspectorLock", (ImTextureID)(uint64_t)icon->GetImGuiTextureID(), size, {0, 1}, {1, 0},
                                    m_ViewLocked ? EditorTheme::Text : EditorTheme::TextLabel);
  else
    toggled = ImGui::Button(m_ViewLocked ? "L##Lock" : "U##Lock", ImVec2(size, size));
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip(m_ViewLocked ? "Locked: keeps showing this whatever is selected (click to unlock)"
                                   : "Lock this inspector to what it shows");
  if (toggled) {
    m_ViewLocked = !m_ViewLocked;
    m_LockedEntity = m_ViewLocked && m_EntitySelection ? m_EntitySelection.GetUUID() : UUID(0);
    if (!m_ViewLocked)
      ShowSelection(); // back to following the selection
  }
  ImGui::SetCursorPos(backup);
  ImGui::Dummy(ImVec2(0.0f, size)); // the row the buttons sit on
}

void InspectorPanel::DrawDebugInfo(Entity entity) {
  CE_PROFILE_FUNCTION();
  if (!entity)
    return;
  ImGui::PushStyleColor(ImGuiCol_Text, EditorTheme::Warning);
  ImGui::TextWrapped("Debug view: engine internals, read-only. Press D again to edit.");
  ImGui::PopStyleColor();
  ImGui::Spacing();

  if (ImGui::TreeNodeEx("Entity##DebugEntity", ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_SpanAvailWidth)) {
    ImGuiDraw::StaticString("ID", std::to_string((uint64_t)entity.GetUUID()));
    ImGuiDraw::StaticString("Handle", std::to_string((uint32_t)(entt::entity)entity));
    const auto &rc = entity.GetComponent<RelationshipComponent>();
    ImGuiDraw::StaticString("Parent", std::to_string((uint64_t)rc.Parent));
    ImGuiDraw::StaticString("Children", std::to_string(rc.Children.size()));
    if (entity.HasComponent<ObjectStateComponent>()) {
      const auto &osc = entity.GetComponent<ObjectStateComponent>();
      ImGuiDraw::StaticString("Active (self / hierarchy)", std::string(osc.SelfActive ? "yes" : "no") + " / " + (osc.HierarchyActive ? "yes" : "no"));
      ImGuiDraw::StaticString("Locked (self / hierarchy)", std::string(osc.SelfLocked ? "yes" : "no") + " / " + (osc.HierarchyLocked ? "yes" : "no"));
      ImGuiDraw::StaticString("Prefab Added", osc.PrefabAdded ? "yes" : "no");
      std::string order;
      for (const auto &name : osc.ComponentOrder)
        order += (order.empty() ? "" : ", ") + name;
      ImGuiDraw::StaticString("Component Order", order.empty() ? "(default)" : order);
      std::string deleted;
      for (const auto &name : osc.DeletedComponents)
        deleted += (deleted.empty() ? "" : ", ") + name;
      ImGuiDraw::StaticString("Deleted Components", deleted.empty() ? "(none)" : deleted);
    }
    ImGui::TreePop();
  }

  if (entity.HasComponent<PrefabLinkComponent>() &&
      ImGui::TreeNodeEx("Prefab Link##DebugPrefab", ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_SpanAvailWidth)) {
    const auto &link = entity.GetComponent<PrefabLinkComponent>();
    std::string prefabName;
    if (Project::GetActive() && Project::GetActive()->GetEditorAssetManager() && link.PrefabID)
      prefabName = Project::GetActive()->GetEditorAssetManager()->GetMetaData(link.PrefabID).AssetName;
    ImGuiDraw::StaticString("Prefab ID", std::to_string((uint64_t)link.PrefabID) + (prefabName.empty() ? "" : " (" + prefabName + ")"));
    ImGuiDraw::StaticString("Last Known Version", std::to_string(link.LastKnownVersion));
    ImGuiDraw::StaticString("Prefab Dirty", link.PrefabDirty ? "yes" : "no");
    std::string deleted;
    for (const auto &name : link.DeletedEntities)
      deleted += (deleted.empty() ? "" : ", ") + name;
    ImGuiDraw::StaticString("Deleted Entities", deleted.empty() ? "(none)" : deleted);
    ImGui::TreePop();
  }
  // Each component's internals (scripts' private fields included) follow, per component:
  // DrawDebugComponents.
}

void DrawEntityOverrideTreeRecursive(Scene *scene, Entity current, bool isRoot, const std::unordered_map<UUID, std::vector<std::string>> &dirtyMap) {
  CE_PROFILE_FUNCTION();
  if (!scene || !current)
    return;

  const UUID entityUUID = current.GetUUID();
  auto it = dirtyMap.find(entityUUID);
  const bool hasDirtyChanges = (it != dirtyMap.end() && !it->second.empty());

  std::string entityName = "Unnamed Entity";
  if (current.HasComponent<NameComponent>()) {
    entityName = current.GetComponent<NameComponent>().Name;
  } else if (current.HasComponent<TagComponent>()) {
    entityName = current.GetComponent<TagComponent>().Tag;
  }

  // Check whether any descendant has dirty entries so parent nodes stay expandable to reach them
  bool hasDirtyDescendant = false;
  if (current.HasComponent<RelationshipComponent>()) {
    const auto &rel = current.GetComponent<RelationshipComponent>();
    for (UUID childUUID : rel.Children) {
      Entity child = scene->GetEntityByUUID(childUUID);
      if (child) {
        auto childIt = dirtyMap.find(child.GetUUID());
        if (childIt != dirtyMap.end() && !childIt->second.empty()) {
          hasDirtyDescendant = true;
          break;
        }
      }
    }
  }

  if (hasDirtyChanges || hasDirtyDescendant) {
    ImGui::PushID(static_cast<uint64_t>(entityUUID));

    const std::string headerTitle = isRoot ? (entityName + " (Root)") : entityName;
    ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_SpanAvailWidth;
    if (!hasDirtyChanges && !hasDirtyDescendant) {
      flags |= ImGuiTreeNodeFlags_Leaf;
    }

    if (ImGui::TreeNodeEx("##OverrideNode", flags, "%s", headerTitle.c_str())) {
      if (hasDirtyChanges) {
        for (const std::string &changeLabel : it->second) {
          ImGui::BulletText("%s", changeLabel.c_str());
        }
      }

      if (current.HasComponent<RelationshipComponent>()) {
        const auto &rel = current.GetComponent<RelationshipComponent>();
        for (UUID childUUID : rel.Children) {
          Entity child = scene->GetEntityByUUID(childUUID);
          if (child) {
            DrawEntityOverrideTreeRecursive(scene, child, /*isRoot=*/false, dirtyMap);
          }
        }
      }

      ImGui::TreePop();
    }

    ImGui::PopID();
  }
}

void InspectorPanel::DrawComponents(Entity selection, bool locked) {
  CE_PROFILE_FUNCTION();
  auto &stateComponent = selection.GetComponent<ObjectStateComponent>();
  auto &nameComponent = selection.GetComponent<NameComponent>();
  auto &tagComponent = selection.GetComponent<TagComponent>();
  auto &layerComponent = selection.GetComponent<LayerComponent>();

  // 1) Top row: Active checkbox, Entity Name, and Lock toggle
  if (ImGui::BeginTable("##InspectorHeaderTop", 3, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_NoPadInnerX)) {
    ImGui::TableSetupColumn("Active", ImGuiTableColumnFlags_WidthFixed, 24.0f);
    ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch, 1.0f);
    ImGui::TableSetupColumn("Lock", ImGuiTableColumnFlags_WidthFixed, 24.0f);

    ImGui::TableNextRow();

    // Active toggle (Unity top-left enable box)
    ImGui::TableSetColumnIndex(0);
    ImGui::AlignTextToFramePadding();
    bool activeState = stateComponent.SelfActive;
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2{2.0f, 2.0f});
    if (ImGui::Checkbox("##VISIBILITY_BUTTON", &activeState)) {
      m_Context->SetEntityActive(selection, activeState);
      stateComponent.EditDirty = true;
      if (PrefabManager::TracksOverrides(selection))
        stateComponent.PrefabDirty = true;
    }


    ImGui::PopStyleVar();
    if (ImGui::IsItemHovered()) {
      ImGui::SetTooltip("Active");
    }

    // Entity name field
    ImGui::TableSetColumnIndex(1);
    ImGui::AlignTextToFramePadding();
    char nameBuffer[256] = {};
    std::snprintf(nameBuffer, sizeof(nameBuffer), "%s", nameComponent.Name.c_str());

    ImGui::PushStyleColor(ImGuiCol_FrameBg, EditorTheme::Field);
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, EditorTheme::FieldHovered);
    ImGui::PushStyleColor(ImGuiCol_FrameBgActive, EditorTheme::FieldActive);
    ImGui::SetNextItemWidth(-1.0f);
    if (ImGui::InputText("##ENTITY_NAME", nameBuffer, sizeof(nameBuffer))) {
      nameComponent.Name = nameBuffer;
      nameComponent.EditDirty = true;
      if (PrefabManager::TracksOverrides(selection))
        nameComponent.PrefabDirty = true;
    }
    ImGui::PopStyleColor(3);

    // Lock toggle on the right
    ImGui::TableSetColumnIndex(2);
    ImGui::AlignTextToFramePadding();
    bool lockState = stateComponent.SelfLocked;
    // Everything else on a locked entity is disabled, but the lock itself has to stay usable
    // or it could never be unlocked from here.
    if (locked)
      ImGui::EndDisabled();
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2{2.0f, 2.0f});
    if (ImGui::Checkbox("##LOCK_BUTTON", &lockState)) {
      m_Context->SetEntityLocked(selection, lockState);
      stateComponent.EditDirty = true;
      if (PrefabManager::TracksOverrides(selection))
        stateComponent.PrefabDirty = true;
      m_Context->MarkDirty();
    }

    ImGui::PopStyleVar();
    if (ImGui::IsItemHovered()) {
      ImGui::SetTooltip(stateComponent.HierarchyLocked && !stateComponent.SelfLocked
                            ? "Locked by a parent" : "Locked");
    }
    if (locked)
      ImGui::BeginDisabled();

    ImGui::EndTable();
  }

  ImGui::Spacing();

  // 2) Second row: Tag and Layer side-by-side
  if (ImGui::BeginTable("##TAGLAYER", 2, ImGuiTableFlags_NoPadInnerX)) {
    ImGui::TableSetupColumn("TagCol", ImGuiTableColumnFlags_WidthStretch, 0.5f);
    ImGui::TableSetupColumn("LayerCol", ImGuiTableColumnFlags_WidthStretch, 0.5f);

    ImGui::TableNextRow();

    ImGui::TableSetColumnIndex(0);
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("Tag");
    ImGui::SameLine(0.0f, 6.0f);
    char tagBuffer[256] = {};
    std::snprintf(tagBuffer, sizeof(tagBuffer), "%s", tagComponent.Tag.c_str());
    ImGui::SetNextItemWidth(-1.0f);
    if (ImGui::InputText("##T", tagBuffer, sizeof(tagBuffer))) {
      tagComponent.Tag = tagBuffer;
      tagComponent.EditDirty = true;
      if (PrefabManager::TracksOverrides(selection))
        tagComponent.PrefabDirty = true;
    }

    ImGui::TableSetColumnIndex(1);
    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("Layer");
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
      ImGui::SetTooltip("Its interaction layer: what it collides with (Project Settings > Layers)");
    ImGui::SameLine(0.0f, 6.0f);
    // The project's interaction layers (an unknown name stays shown until it's changed).
    LayerSettings &layers = Project::GetConfig().Layers;
    const int current = layers.InteractionIndex(layerComponent.Layer);
    const std::string shown = current >= 0 ? layers.Interaction[current] : layerComponent.Layer + " (not a layer)";
    bool layerChanged = false;
    ImGui::SetNextItemWidth(-1.0f);
    if (ImGui::BeginCombo("##L", shown.c_str())) {
      for (int i = 0; i < LayerSettings::kCount; ++i)
        if (!layers.Interaction[i].empty() && ImGui::Selectable(layers.Interaction[i].c_str(), i == current)) {
          layerComponent.Layer = i == 0 ? std::string() : layers.Interaction[i];
          layerChanged = true;
        }
      ImGui::EndCombo();
    }
    ImGui::EndTable();

    ImGui::AlignTextToFramePadding();
    ImGui::TextDisabled("Render Layers");
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
      ImGui::SetTooltip("Which cameras draw it (their Culling Mask; Project Settings > Layers)");
    ImGui::SameLine(0.0f, 6.0f);
    layerChanged |= ImGuiDraw::LayerMask("##RenderLayers", layerComponent.RenderLayers, layers.Render.data(), LayerSettings::kCount);
    if (layerChanged) {
      layerComponent.EditDirty = true;
      layerComponent.RuntimeDirty = true;
      if (PrefabManager::TracksOverrides(selection))
        layerComponent.PrefabDirty = true;
      if (selection.HasComponent<Rigidbody2DComponent>() || selection.HasComponent<Rigidbody3DComponent>())
        Physics::Get().EnableCollider(selection, true); // (while playing: the body takes its new layer)
    }
  }

  bool removePrefabComponent = false;
  AssetHandle prefabLinkHandle = 0;
  if (selection.HasComponent<PrefabLinkComponent>()) {
    auto &prefabLink = selection.GetComponent<PrefabLinkComponent>();
    auto assetManager = Project::GetActive()->GetEditorAssetManager();

    std::string prefabLabel = "Prefab";
    if (prefabLink.PrefabID != 0 && AssetManager::IsAssetHandleValid(prefabLink.PrefabID)) {
      const auto &prefabMeta = assetManager->GetMetaData(prefabLink.PrefabID);
      prefabLabel = prefabMeta.AssetName.empty() ? prefabMeta.FilePath.stem().string() : prefabMeta.AssetName;
    }

    ImGui::Spacing();
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 3.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{8.0f, 5.0f});

    // ImVec2(0.0f, 0.0f) with AutoResizeY expands to full available width and wraps to content height
    if (ImGui::BeginChild("##PrefabInfoBar", ImVec2(0.0f, 0.0f),
                          ImGuiChildFlags_AutoResizeY | ImGuiChildFlags_AlwaysUseWindowPadding)) {
      ImGui::AlignTextToFramePadding();
      ImGui::TextUnformatted(("Prefab: " + prefabLabel).c_str());

      if (ImGui::SmallButton("Overrides")) {
        ImGui::OpenPopup("PrefabOverridesPopup");
      }

      // Left-aligned action buttons
      if (ImGui::BeginPopup("PrefabOverridesPopup")) {
        auto dirtyMap = PrefabManager::Get().GetDirtyEntities(prefabLink.PrefabID, selection);

        const UUID deletedBucketKey{1};
        auto deletedIt = dirtyMap.find(deletedBucketKey);
        const bool hasDeletedEntries = (deletedIt != dirtyMap.end() && !deletedIt->second.empty());

        bool anyEntityChanges = false;
        for (const auto &[uuid, changes] : dirtyMap) {
          if (uuid != deletedBucketKey && !changes.empty()) {
            anyEntityChanges = true;
            break;
          }
        }

        ImGui::TextUnformatted("Prefab Overrides");
        ImGui::Separator();

        if (!anyEntityChanges && !hasDeletedEntries) {
          ImGui::TextDisabled("No overrides detected.");
        } else {
          if (anyEntityChanges) {
            DrawEntityOverrideTreeRecursive(m_Context.get(), selection, /*isRoot=*/true, dirtyMap);
          }

          if (hasDeletedEntries) {
            if (anyEntityChanges) {
              ImGui::Spacing();
            }
            ImGuiTreeNodeFlags delFlags = ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_SpanAvailWidth;
            if (ImGui::TreeNodeEx("Deleted Entities##PrefabDeletedGroup", delFlags)) {
              ImGui::PushStyleColor(ImGuiCol_Text, EditorTheme::Error);
              for (const std::string &deletedEntry : deletedIt->second) {
                ImGui::BulletText("%s", deletedEntry.c_str());
              }
              ImGui::PopStyleColor();
              ImGui::TreePop();
            }
          }

          ImGui::Separator();
          if (ImGui::Button("Apply All")) {
            PrefabManager::Get().ApplyOverridesToPrefab(prefabLink.PrefabID, selection);
          }
          ImGui::SameLine();
          if (ImGui::Button("Revert All")) {
            m_Context->RecursiveUpdatePrefabs(selection.GetUUID(), true);
          }
        }

        ImGui::EndPopup();
      }

      ImGui::SameLine();
      if (ImGui::SmallButton("Unpack")) {
        removePrefabComponent = true;
      }

      // Right-aligned "Open" button
      const char *openLabel = "Open";
      const float openWidth = ImGui::CalcTextSize(openLabel).x + ImGui::GetStyle().FramePadding.x * 2.0f;
      const float rightEdge = ImGui::GetWindowContentRegionMax().x;
      if (rightEdge - openWidth > ImGui::GetCursorPosX()) {
        ImGui::SameLine(rightEdge - openWidth);
      } else {
        ImGui::SameLine();
      }
      if (ImGui::SmallButton(openLabel)) {
        prefabLinkHandle = prefabLink.PrefabID;
      }
    }
    ImGui::EndChild();

    ImGui::PopStyleVar(2);
  }


  ImGui::Spacing();
  ImGui::Separator();

  if (DrawComponentsHelper(selection)) {
    auto assetManager = Project::GetActive()->GetEditorAssetManager();
    m_Context->MarkDirty();
  }

  ImGui::Dummy(ImVec2{ImGui::GetContentRegionAvail().x, 50});


  if (removePrefabComponent) {
    selection.RemoveComponent<PrefabLinkComponent>();
  }

  if (prefabLinkHandle) {
    Application::Get().SubmitToMainThread([prefabLinkHandle](){
      Application::Get().OpenSceneFromHandle(prefabLinkHandle);
    });
  }
}

void InspectorPanel::DrawAsset(const AssetHandle &handle) {
  CE_PROFILE_FUNCTION();
  auto assetManager = Project::GetActive()->GetEditorAssetManager();
  // A locked (or restored) asset may have been deleted, or be from another project.
  const Ref<Asset> asset = assetManager->IsAssetHandleValid(handle) ? assetManager->GetAsset(handle) : nullptr;
  if (!asset) {
    ImGui::TextDisabled("The locked asset isn't in this project (deleted, or another project is open).");
    ImGui::TextDisabled("Unlock to follow the selection again.");
    return;
  }

  // An asset with an editor: its details scroll on their own above a fixed Edit bar (pinning the
  // button by moving the cursor made the window's scrollbar come and go).
  const bool editable = EditorExtensions::CanOpenAsset(asset->GetType());
  const float editHeight = ImGui::GetFrameHeight() * 1.4f;
  if (editable)
    ImGui::BeginChild("##AssetDetails", ImVec2(0.0f, -(editHeight + ImGui::GetStyle().ItemSpacing.y * 2.0f)));

  switch (asset->GetType()) {
    case AssetType::Scene: {
      DrawSceneAsset(asset, handle);
      break;
    }
    case AssetType::Texture2D: {
      DrawTexture2DAsset(asset, handle);
      break;
    }
    case AssetType::TextureAtlas: {
      DrawTextureAtlasAsset(asset, handle);
      break;
    }
    case AssetType::Prefab: {
      DrawPrefabAsset(asset, handle);
      break;
    }
    case AssetType::Font: {
      DrawFontAsset(asset, handle);
      break;
    }
    case AssetType::Shader: {
      // The Shader Editor does the editing; here, what it is and whether it compiles.
      auto shader = std::static_pointer_cast<ShaderAsset>(asset);
      const auto &meta = Project::GetActive()->GetEditorAssetManager()->GetMetaData(handle);
      ImGui::Spacing();
      ImGuiDraw::StaticString("Shader", meta.AssetName);
      ImGuiDraw::StaticString("Target", ShaderTargetName(shader->Target));
      ImGuiDraw::StaticString("Authored As", shader->Mode == ShaderAuthoring::Nodes ? "Nodes" : "Code");
      ImGuiDraw::StaticString("Status", shader->HasErrors() ? "Doesn't compile" : "Compiled");
      if (shader->HasErrors()) {
        ImGui::PushStyleColor(ImGuiCol_Text, EditorTheme::Error);
        ImGui::TextWrapped("%s", shader->GetErrors().c_str());
        ImGui::PopStyleColor();
      }
      break;
    }
    case AssetType::Material: {
      DrawMaterialAsset(asset, handle);
      break;
    }
    case AssetType::Mesh: {
      DrawMeshAsset(asset, handle);
      break;
    }
    default:
      break;
  }

  // Edit: the asset in its editor (Shader, Material, Mesh, Texture Editor...), at the bottom.
  if (editable) {
    ImGui::EndChild();
    ImGui::Separator();
    ImGui::PushStyleColor(ImGuiCol_Button, EditorTheme::Selection);
    if (ImGui::Button("Edit", ImVec2(-FLT_MIN, editHeight)))
      EditorExtensions::OpenAsset(handle);
    ImGui::PopStyleColor();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
      if (const std::string *label = EditorExtensions::GetAssetOpenerLabel(asset->GetType()))
        ImGui::SetTooltip("%s", label->c_str());
  }
}

void InspectorPanel::DrawSceneAsset(const Ref<Asset> &asset, const AssetHandle &handle) {
  CE_PROFILE_FUNCTION();
  Ref<Scene> sceneAsset = (Ref<Scene> &)asset;

  auto assetManager = Project::GetActive()->GetEditorAssetManager();
  Asset::MetaData currentMetaData = assetManager->GetMetaData(handle);

  static AssetHandle s_TrackedSceneHandle = 0;
  static Asset::MetaData s_SceneMetaDataBuffer = currentMetaData;

  if (s_TrackedSceneHandle != handle || s_SceneMetaDataBuffer.FilePath != currentMetaData.FilePath) {
    s_TrackedSceneHandle = handle;
    s_SceneMetaDataBuffer = currentMetaData;
  }

  ImGui::SeparatorText("Scene Asset");
  ImGuiDraw::TextEdit("Name", s_SceneMetaDataBuffer.AssetName);

  if (!s_SceneMetaDataBuffer.SourceFilePath.empty()) {
    ImGuiDraw::StaticString("Source File", s_SceneMetaDataBuffer.SourceFilePath.generic_string());
  }

  bool isDirty = (s_SceneMetaDataBuffer.AssetName != currentMetaData.AssetName);

  ImGui::Spacing();
  ImGui::Separator();
  ImGui::Spacing();

  float buttonWidth = 80.0f;
  float spacing = ImGui::GetStyle().ItemSpacing.x;
  float rightAlignX = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - (buttonWidth * 2.0f + spacing);
  if (rightAlignX > ImGui::GetCursorPosX()) {
    ImGui::SetCursorPosX(rightAlignX);
  }

  ImGui::BeginDisabled(!isDirty);
  if (ImGui::Button("Revert", ImVec2(buttonWidth, 0.0f))) {
    s_SceneMetaDataBuffer = currentMetaData;
  }
  ImGui::SameLine();
  if (ImGui::Button("Apply", ImVec2(buttonWidth, 0.0f))) {
    const std::filesystem::path assetRoot = std::filesystem::absolute(Project::GetAssetDirectory());

    if (!s_SceneMetaDataBuffer.FilePath.empty()) {
      std::filesystem::path oldAssetAbs = std::filesystem::absolute(assetRoot / s_SceneMetaDataBuffer.FilePath);
      std::filesystem::path newAssetAbs = oldAssetAbs.parent_path() / (s_SceneMetaDataBuffer.AssetName + ".catsceneasset");

      if (oldAssetAbs != newAssetAbs && std::filesystem::exists(oldAssetAbs)) {
        std::filesystem::copy_file(oldAssetAbs, newAssetAbs, std::filesystem::copy_options::overwrite_existing);
        std::filesystem::remove(oldAssetAbs);
        s_SceneMetaDataBuffer.FilePath = std::filesystem::relative(newAssetAbs, assetRoot);
      }
    }

    if (!s_SceneMetaDataBuffer.SourceFilePath.empty()) {
      std::filesystem::path oldSourceAbs = std::filesystem::absolute(assetRoot / s_SceneMetaDataBuffer.SourceFilePath);
      std::string sourceExt = oldSourceAbs.extension().string();
      std::filesystem::path newSourceAbs = oldSourceAbs.parent_path() / (s_SceneMetaDataBuffer.AssetName + sourceExt);

      if (oldSourceAbs != newSourceAbs && std::filesystem::exists(oldSourceAbs)) {
        std::filesystem::copy_file(oldSourceAbs, newSourceAbs, std::filesystem::copy_options::overwrite_existing);
        std::filesystem::remove(oldSourceAbs);
        s_SceneMetaDataBuffer.SourceFilePath = std::filesystem::relative(newSourceAbs, assetRoot);
      }
    }

    assetManager->ReloadAssetWithNewMetaData(handle, s_SceneMetaDataBuffer);
    s_SceneMetaDataBuffer = assetManager->GetMetaData(handle);
  }
  ImGui::EndDisabled();
}

void InspectorPanel::DrawTexture2DAsset(const Ref<Asset> &asset, const AssetHandle &handle) {
  CE_PROFILE_FUNCTION();
  static std::vector<const char *> s_TextureFormats = {
    "R8",
    "RGB8",
    "RGBA8",
  };

  static std::vector<const char *> s_TextureFilters = {"Linear", "Nearest"};

  static std::vector<const char *> s_TextureWrapFilters = {
    "Repeat",
    "Mirrored Repeat",
    "Clamp To Edge",
    "Clamp To Border",
  };

  Ref<Texture2D> textureAsset = (Ref<Texture2D> &)asset;

  Asset::MetaData currentMetaData = Project::GetActive()->GetEditorAssetManager()->GetMetaData(handle);
  static AssetHandle s_TrackedHandle = 0;
  static Asset::MetaData s_MetaDataBuffer = currentMetaData;

  // Reset buffer when switching selected assets or if underlying metadata changed externally
  if (s_TrackedHandle != handle || s_MetaDataBuffer.FilePath != currentMetaData.FilePath) {
    s_TrackedHandle = handle;
    s_MetaDataBuffer = currentMetaData;
  }

  ImGui::SeparatorText("Texture Settings");

  ImGuiDraw::TextEdit("Name", s_MetaDataBuffer.AssetName);
  ImGuiDraw::DataField("Source Image", s_MetaDataBuffer.SourceFilePath.generic_string());

  if (ImGui::BeginDragDropTarget()) {
    if (const ImGuiPayload *payload = ImGui::AcceptDragDropPayload("ASSET_BROWSER_ITEM")) {
      const char *raw_str = static_cast<const char *>(payload->Data);
      size_t len = static_cast<size_t>(payload->DataSize);
      if (len > 0 && raw_str[len - 1] == '\0') {
        --len;
      }

      std::string_view sv(raw_str, len);
      unsigned long parsedID = 0;
      auto [ptr, ec] = std::from_chars(sv.data(), sv.data() + sv.size(), parsedID);
      bool isAssetHandle = (ec == std::errc() && ptr == sv.data() + sv.size());

      if (!isAssetHandle && !sv.empty()) {
        std::filesystem::path droppedPath(sv);

        // If the payload is relative to the active asset browser directory, resolve it;
        // if already relative to AssetDirectory or absolute, resolve appropriately.
        std::filesystem::path candidatePath = droppedPath.is_absolute()
          ? droppedPath
          : (std::filesystem::exists(droppedPath)
              ? (droppedPath)
              : std::filesystem::absolute(droppedPath));

        std::string ext = candidatePath.extension().string();
        for (char &ch : ext) {
          ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        }

        const bool isSupportedImage =
          ext == ".png" || ext == ".jpg" || ext == ".jpeg" ||
          ext == ".tga" || ext == ".bmp" || ext == ".psd";

        if (isSupportedImage && std::filesystem::exists(candidatePath)) {
          std::filesystem::path relSource = std::filesystem::relative(candidatePath, Project::GetAssetDirectory());
          if (!relSource.empty() && relSource.native().front() != '.') {
            s_MetaDataBuffer.SourceFilePath = relSource;
          } else {
            s_MetaDataBuffer.SourceFilePath = candidatePath;
          }
        }
      }
    }
    ImGui::EndDragDropTarget();
  }


  ImGuiDraw::Combo("Min Filter", (int &)s_MetaDataBuffer.TextureMinFilter, s_TextureFilters);
  ImGuiDraw::Combo("Mag Filter", (int &)s_MetaDataBuffer.TextureMagFilter, s_TextureFilters);
  ImGuiDraw::Combo("Wrap Mode", (int &)s_MetaDataBuffer.TextureWrap, s_TextureWrapFilters);
  ImGuiDraw::StaticString("Format", ImageFormatToString(s_MetaDataBuffer.TextureFormat));
 
  if (textureAsset) {
    uint32_t w = textureAsset->GetWidth();
    uint32_t h = textureAsset->GetHeight();
    ImGui::Spacing();
    ImGui::TextDisabled("%ux%u  |  %s", w, h, ImageFormatToString(s_MetaDataBuffer.TextureFormat).c_str());

    if (w > 0 && h > 0) {
      float availWidth = ImGui::GetContentRegionAvail().x;
      float previewSize = std::clamp(availWidth * 0.65f, 64.0f, 192.0f);
      float aspect = static_cast<float>(w) / static_cast<float>(h);
      ImVec2 imageSize = (aspect >= 1.0f)
        ? ImVec2(previewSize, previewSize / aspect)
        : ImVec2(previewSize * aspect, previewSize);

      // Center preview horizontally
      float cursorX = ImGui::GetCursorPosX() + (availWidth - imageSize.x) * 0.5f;
      if (cursorX > ImGui::GetCursorPosX()) {
        ImGui::SetCursorPosX(cursorX);
      }
      ImGui::Image((ImTextureID)(uint64_t)(textureAsset->GetImGuiTextureID()), imageSize, {0,1}, {1,0});
    }
  }

  // Dirty check against live metadata
  bool isDirty =
    (s_MetaDataBuffer.AssetName != currentMetaData.AssetName) ||
    (s_MetaDataBuffer.SourceFilePath != currentMetaData.SourceFilePath) ||
    (s_MetaDataBuffer.TextureMinFilter != currentMetaData.TextureMinFilter) ||
    (s_MetaDataBuffer.TextureMagFilter != currentMetaData.TextureMagFilter) ||
    (s_MetaDataBuffer.TextureWrap != currentMetaData.TextureWrap) ||
    (s_MetaDataBuffer.TextureFormat != currentMetaData.TextureFormat);

  ImGui::Spacing();
  ImGui::Separator();
  ImGui::Spacing();

  // Unity-style Revert + Apply row aligned to the right
  float buttonWidth = 80.0f;
  float spacing = ImGui::GetStyle().ItemSpacing.x;
  float rightAlignX = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - (buttonWidth * 2.0f + spacing);
  if (rightAlignX > ImGui::GetCursorPosX()) {
    ImGui::SetCursorPosX(rightAlignX);
  }

  ImGui::BeginDisabled(!isDirty);
  if (ImGui::Button("Revert", ImVec2(buttonWidth, 0.0f))) {
    s_MetaDataBuffer = currentMetaData;
    isDirty = false;
  }
  ImGui::SameLine();
  if (ImGui::Button("Apply", ImVec2(buttonWidth, 0.0f))) {
    std::filesystem::path oldAssetPath = std::filesystem::absolute(Project::GetAssetDirectory() / s_MetaDataBuffer.FilePath);
    std::string newAssetName = s_MetaDataBuffer.AssetName + ".cattextureasset";
    std::filesystem::path newAssetPath = std::filesystem::absolute(
      Project::GetAssetDirectory() / s_MetaDataBuffer.FilePath.parent_path() / newAssetName
    );

    if (newAssetPath != oldAssetPath) {
      std::filesystem::copy(oldAssetPath, newAssetPath, std::filesystem::copy_options::overwrite_existing);
      std::filesystem::remove(oldAssetPath);
      s_MetaDataBuffer.FilePath = std::filesystem::relative(newAssetPath, Project::GetAssetDirectory());
    }

    Project::GetActive()->GetEditorAssetManager()->ReloadAssetWithNewMetaData(handle, s_MetaDataBuffer);
    s_MetaDataBuffer = Project::GetActive()->GetEditorAssetManager()->GetMetaData(handle);
  }
  ImGui::EndDisabled();
}

void InspectorPanel::DrawTextureAtlasAsset(const Ref<Asset> &asset, const AssetHandle &handle) {
  CE_PROFILE_FUNCTION();
  Ref<TextureAtlas> atlas = std::static_pointer_cast<TextureAtlas>(asset);
  if (!atlas)
    return;

  auto assetManager = Project::GetActive()->GetEditorAssetManager();
  Asset::MetaData currentMetaData = assetManager->GetMetaData(handle);

  static AssetHandle s_TrackedAtlasHandle = 0;
  static Asset::MetaData s_AtlasMetaDataBuffer;
  static bool s_HalfTexelInsetBuffer = true;

  if (s_TrackedAtlasHandle != handle || s_AtlasMetaDataBuffer.FilePath != currentMetaData.FilePath) {
    s_TrackedAtlasHandle = handle;
    s_AtlasMetaDataBuffer = currentMetaData;
    s_HalfTexelInsetBuffer = atlas->GetHalfTexelInset();
  }

  ImGui::SeparatorText("Texture Atlas");

  // ---- Editable ----
  ImGuiDraw::TextEdit("Name", s_AtlasMetaDataBuffer.AssetName);
  DrawTextureHandleField("Root Texture", s_AtlasMetaDataBuffer.RootTexture);
  ImGuiDraw::CheckBox("Half Texel Inset", s_HalfTexelInsetBuffer);
  ImGui::TextDisabled("Turn off for Nearest-filtered pixel art.");

  // ---- Information ----
  ImGui::Spacing();
  ImGui::SeparatorText("Information");
  if (!s_AtlasMetaDataBuffer.SourceFilePath.empty())
    ImGuiDraw::StaticString("Source File", s_AtlasMetaDataBuffer.SourceFilePath.generic_string());

  const glm::ivec2 texSize = atlas->GetTextureSize();
  ImGuiDraw::StaticString("Texture Size", atlas->HasValidTexture()
                                              ? std::to_string(texSize.x) + " x " + std::to_string(texSize.y)
                                              : std::string("unknown"));
  ImGuiDraw::StaticString("Regions", std::to_string(atlas->GetRegionCount()));

  const bool textureChanged = s_AtlasMetaDataBuffer.RootTexture != currentMetaData.RootTexture;
  if (textureChanged)
    ImGui::TextColored(EditorTheme::Warning,
                       "Applying a new texture re-clamps regions to its size on load.");

  const std::vector<std::string> problems = atlas->Validate();
  if (!problems.empty()) {
    const std::string header = "Problems (" + std::to_string(problems.size()) + ")###AtlasProblems";
    ImGui::PushStyleColor(ImGuiCol_Text, EditorTheme::Warning);
    const bool open = ImGui::TreeNodeEx(header.c_str(), ImGuiTreeNodeFlags_SpanAvailWidth);
    ImGui::PopStyleColor();
    if (open) {
      for (const std::string &p : problems)
        ImGui::BulletText("%s", p.c_str());
      ImGui::TreePop();
    }
  }

  // ---- Preview: the texture with each region outlined ----
  Ref<Texture2D> texture = AssetManager::GetAsset<Texture2D>(atlas->GetTexture());
  if (texture && texture->GetWidth() > 0 && texture->GetHeight() > 0) {
    ImGui::Spacing();
    const float w = (float)texture->GetWidth();
    const float h = (float)texture->GetHeight();
    const float availWidth = ImGui::GetContentRegionAvail().x;
    const float previewWidth = std::clamp(availWidth, 64.0f, 384.0f);
    const ImVec2 imageSize(previewWidth, previewWidth * h / w);

    const float cursorX = ImGui::GetCursorPosX() + (availWidth - imageSize.x) * 0.5f;
    if (cursorX > ImGui::GetCursorPosX())
      ImGui::SetCursorPosX(cursorX);

    ImGui::Image((ImTextureID)(uint64_t)texture->GetImGuiTextureID(), imageSize, {0, 1}, {1, 0});

    const ImVec2 min = ImGui::GetItemRectMin();
    ImDrawList *dl = ImGui::GetWindowDrawList();
    const auto &regions = atlas->GetRegions();
    const size_t outlineCap = 2048; // keep a huge atlas from flooding the draw list
    for (size_t i = 0; i < regions.size() && i < outlineCap; ++i) {
      const AtlasRegion &r = regions[i];
      const ImVec2 a(min.x + r.Pos.x / w * imageSize.x, min.y + r.Pos.y / h * imageSize.y);
      const ImVec2 b(min.x + (r.Pos.x + r.Size.x) / w * imageSize.x,
                     min.y + (r.Pos.y + r.Size.y) / h * imageSize.y);
      dl->AddRect(a, b, IM_COL32(80, 200, 255, 200));
    }
  }

  // The custom region editor will hook in here.
  ImGui::Spacing();
  if (ImGui::Button("Open Region Editor", ImVec2(-1.0f, 0.0f)))
    AtlasEditorPanel::Open(handle);

  // ---- Dirty check, Revert / Apply ----
  const bool isDirty =
      (s_AtlasMetaDataBuffer.AssetName != currentMetaData.AssetName) ||
      (s_AtlasMetaDataBuffer.RootTexture != currentMetaData.RootTexture) ||
      (s_HalfTexelInsetBuffer != atlas->GetHalfTexelInset());

  ImGui::Spacing();
  ImGui::Separator();
  ImGui::Spacing();

  float buttonWidth = 80.0f;
  float spacing = ImGui::GetStyle().ItemSpacing.x;
  float rightAlignX = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - (buttonWidth * 2.0f + spacing);
  if (rightAlignX > ImGui::GetCursorPosX())
    ImGui::SetCursorPosX(rightAlignX);

  ImGui::BeginDisabled(!isDirty);
  if (ImGui::Button("Revert", ImVec2(buttonWidth, 0.0f))) {
    s_AtlasMetaDataBuffer = currentMetaData;
    s_HalfTexelInsetBuffer = atlas->GetHalfTexelInset();
  }
  ImGui::SameLine();
  if (ImGui::Button("Apply", ImVec2(buttonWidth, 0.0f))) {
    const std::filesystem::path assetRoot = std::filesystem::absolute(Project::GetAssetDirectory());

    if (!s_AtlasMetaDataBuffer.FilePath.empty()) {
      std::filesystem::path oldAssetAbs = std::filesystem::absolute(assetRoot / s_AtlasMetaDataBuffer.FilePath);
      std::filesystem::path newAssetAbs = oldAssetAbs.parent_path() / (s_AtlasMetaDataBuffer.AssetName + ".cattextureatlasasset");

      if (oldAssetAbs != newAssetAbs && std::filesystem::exists(oldAssetAbs)) {
        std::filesystem::copy_file(oldAssetAbs, newAssetAbs, std::filesystem::copy_options::overwrite_existing);
        std::filesystem::remove(oldAssetAbs);
        s_AtlasMetaDataBuffer.FilePath = std::filesystem::relative(newAssetAbs, assetRoot);
      }
    }

    if (!s_AtlasMetaDataBuffer.SourceFilePath.empty()) {
      std::filesystem::path oldSourceAbs = std::filesystem::absolute(assetRoot / s_AtlasMetaDataBuffer.SourceFilePath);
      std::filesystem::path newSourceAbs = oldSourceAbs.parent_path() / (s_AtlasMetaDataBuffer.AssetName + ".cattextureatlas");

      if (oldSourceAbs != newSourceAbs && std::filesystem::exists(oldSourceAbs)) {
        std::filesystem::copy_file(oldSourceAbs, newSourceAbs, std::filesystem::copy_options::overwrite_existing);
        std::filesystem::remove(oldSourceAbs);
        s_AtlasMetaDataBuffer.SourceFilePath = std::filesystem::relative(newSourceAbs, assetRoot);
      }

      // The inset lives in the raw file and the reload re-reads that file, so write it first.
      // The atlas still has its old texture here, so regions are saved unclamped.
      // A texture swap only clamps them in memory after the reload.
      atlas->SetHalfTexelInset(s_HalfTexelInsetBuffer);
      AtlasSerializer::Serialize(assetRoot / s_AtlasMetaDataBuffer.SourceFilePath, atlas);
    }

    // (`texture` is the current one: null for an atlas without a texture yet, so not it.)
    if (s_AtlasMetaDataBuffer.RootTexture != atlas->GetTexture()) {
      atlas->SetTexture(s_AtlasMetaDataBuffer.RootTexture);
      AtlasSerializer::Serialize(assetRoot / s_AtlasMetaDataBuffer.SourceFilePath, atlas);
    }

    assetManager->ReloadAssetWithNewMetaData(handle, s_AtlasMetaDataBuffer);
    s_AtlasMetaDataBuffer = assetManager->GetMetaData(handle);
  }
  ImGui::EndDisabled();
}

void InspectorPanel::DrawPrefabAsset(const Ref<Asset> &asset, const AssetHandle &handle) {
  CE_PROFILE_FUNCTION();
  Ref<Prefab> prefabAsset = (Ref<Prefab> &)asset;

  auto assetManager = Project::GetActive()->GetEditorAssetManager();
  Asset::MetaData currentMetaData = assetManager->GetMetaData(handle);

  static AssetHandle s_TrackedPrefabHandle = 0;
  static Asset::MetaData s_PrefabMetaDataBuffer = currentMetaData;

  if (s_TrackedPrefabHandle != handle || s_PrefabMetaDataBuffer.FilePath != currentMetaData.FilePath) {
    s_TrackedPrefabHandle = handle;
    s_PrefabMetaDataBuffer = currentMetaData;
  }

  ImGui::SeparatorText("Prefab Asset");
  ImGuiDraw::TextEdit("Name", s_PrefabMetaDataBuffer.AssetName);

  if (!s_PrefabMetaDataBuffer.SourceFilePath.empty()) {
    ImGuiDraw::StaticString("Source File", s_PrefabMetaDataBuffer.SourceFilePath.generic_string());
  }

  bool isDirty = (s_PrefabMetaDataBuffer.AssetName != currentMetaData.AssetName);

  ImGui::Spacing();
  ImGui::Separator();
  ImGui::Spacing();

  float buttonWidth = 80.0f;
  float spacing = ImGui::GetStyle().ItemSpacing.x;
  float rightAlignX = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - (buttonWidth * 2.0f + spacing);
  if (rightAlignX > ImGui::GetCursorPosX()) {
    ImGui::SetCursorPosX(rightAlignX);
  }

  ImGui::BeginDisabled(!isDirty);
  if (ImGui::Button("Revert", ImVec2(buttonWidth, 0.0f))) {
    s_PrefabMetaDataBuffer = currentMetaData;
  }
  ImGui::SameLine();
  if (ImGui::Button("Apply", ImVec2(buttonWidth, 0.0f))) {
    const std::filesystem::path assetRoot = std::filesystem::absolute(Project::GetAssetDirectory());

    if (!s_PrefabMetaDataBuffer.FilePath.empty()) {
      std::filesystem::path oldAssetAbs = std::filesystem::absolute(assetRoot / s_PrefabMetaDataBuffer.FilePath);
      std::filesystem::path newAssetAbs = oldAssetAbs.parent_path() / (s_PrefabMetaDataBuffer.AssetName + ".catprefabasset");

      if (oldAssetAbs != newAssetAbs && std::filesystem::exists(oldAssetAbs)) {
        std::filesystem::copy_file(oldAssetAbs, newAssetAbs, std::filesystem::copy_options::overwrite_existing);
        std::filesystem::remove(oldAssetAbs);
        s_PrefabMetaDataBuffer.FilePath = std::filesystem::relative(newAssetAbs, assetRoot);
      }
    }

    if (!s_PrefabMetaDataBuffer.SourceFilePath.empty()) {
      std::filesystem::path oldSourceAbs = std::filesystem::absolute(assetRoot / s_PrefabMetaDataBuffer.SourceFilePath);
      std::string sourceExt = oldSourceAbs.extension().string();
      std::filesystem::path newSourceAbs = oldSourceAbs.parent_path() / (s_PrefabMetaDataBuffer.AssetName + sourceExt);

      if (oldSourceAbs != newSourceAbs && std::filesystem::exists(oldSourceAbs)) {
        std::filesystem::copy_file(oldSourceAbs, newSourceAbs, std::filesystem::copy_options::overwrite_existing);
        std::filesystem::remove(oldSourceAbs);
        s_PrefabMetaDataBuffer.SourceFilePath = std::filesystem::relative(newSourceAbs, assetRoot);
      }
    }

    assetManager->ReloadAssetWithNewMetaData(handle, s_PrefabMetaDataBuffer);
    s_PrefabMetaDataBuffer = assetManager->GetMetaData(handle);
  }
  ImGui::EndDisabled();
}

// Draws a line of text with a font's own glyphs, so the preview is exactly what the bake produced.
// Returns the height used.
static float DrawFontSample(const Font &font, const std::string &text, float drawnSize, ImU32 color) {
  CE_PROFILE_FUNCTION();
  const Ref<Texture2D> &atlas = font.GetAtlasTexture();
  if (!atlas)
    return 0.0f;

  const float scale = font.ScaleFor(drawnSize);
  const float lineHeight = font.GetLineHeight() * scale;
  const float availWidth = ImGui::GetContentRegionAvail().x;
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  ImDrawList *dl = ImGui::GetWindowDrawList();
  const ImTextureID tex = (ImTextureID)(uint64_t)atlas->GetImGuiTextureID();

  float penX = origin.x;
  float baseline = origin.y + font.GetAscent() * scale;
  int lines = 1;
  for (size_t i = 0; i < text.size();) {
    const uint32_t cp = Font::NextCodepoint(text, i);
    if (cp == '\n') {
      penX = origin.x;
      baseline += lineHeight;
      ++lines;
      continue;
    }
    const FontGlyph *g = font.GetGlyphOrFallback(cp);
    if (!g)
      continue;
    if (penX + g->Advance * scale > origin.x + availWidth && penX > origin.x) { // wrap
      penX = origin.x;
      baseline += lineHeight;
      ++lines;
    }
    if (g->Size.x > 0.0f && g->Size.y > 0.0f) {
      // Glyph quads are Y up from the pen; the screen is Y down.
      const ImVec2 p0(penX + g->Offset.x * scale, baseline - (g->Offset.y + g->Size.y) * scale);
      const ImVec2 p1(p0.x + g->Size.x * scale, p0.y + g->Size.y * scale);
      dl->AddImage(tex, p0, p1, ImVec2(g->UVMin.x, g->UVMax.y), ImVec2(g->UVMax.x, g->UVMin.y), color);
    }
    penX += g->Advance * scale;
  }

  const float height = lineHeight * (float)lines;
  ImGui::Dummy(ImVec2(availWidth, height));
  return height;
}

void InspectorPanel::DrawFontAsset(const Ref<Asset> &asset, const AssetHandle &handle) {
  CE_PROFILE_FUNCTION();
  static std::vector<const char *> s_Charsets = {
    "Basic Latin", "Latin-1", "Latin Extended", "Greek", "Cyrillic",
  };

  Ref<Font> font = std::static_pointer_cast<Font>(asset);
  if (!font)
    return;

  auto assetManager = Project::GetActive()->GetEditorAssetManager();
  const bool isEngineFont = assetManager->IsEngineAsset(handle);
  Asset::MetaData currentMetaData = assetManager->GetMetaData(handle);

  static AssetHandle s_TrackedFontHandle = 0;
  static Asset::MetaData s_FontMetaDataBuffer;
  static std::string s_SampleText = "The quick brown fox jumps over the lazy dog";
  static float s_SampleSize = 32.0f;
  static bool s_SampleOnLight = false;

  if (s_TrackedFontHandle != handle || s_FontMetaDataBuffer.FilePath != currentMetaData.FilePath) {
    s_TrackedFontHandle = handle;
    s_FontMetaDataBuffer = currentMetaData;
  }

  ImGui::SeparatorText(isEngineFont ? "Font (Engine)" : "Font");
  if (isEngineFont)
    ImGui::TextDisabled("Built-in font from Resources/Fonts. Read-only.");

  // ---- Editable ----
  ImGui::BeginDisabled(isEngineFont);
  ImGuiDraw::TextEdit("Name", s_FontMetaDataBuffer.AssetName);

  ImGui::Spacing();
  ImGui::SeparatorText("Bake Settings");
  ImGuiDraw::Vec1("Pixel Size", s_FontMetaDataBuffer.FontPixelSize, 1.0f, 8.0f, 256.0f);
  ImGuiDraw::Int1("Oversample", s_FontMetaDataBuffer.FontOversample, 1, 1, 4);
  ImGuiDraw::Int1("Padding", s_FontMetaDataBuffer.FontPadding, 1, 0, 16);
  ImGuiDraw::Combo("Charset", s_FontMetaDataBuffer.FontCharset, s_Charsets);
  ImGui::EndDisabled();

  // Drag widgets can be typed into past their range.
  s_FontMetaDataBuffer.FontPixelSize = std::clamp(s_FontMetaDataBuffer.FontPixelSize, 8.0f, 256.0f);
  s_FontMetaDataBuffer.FontOversample = std::clamp(s_FontMetaDataBuffer.FontOversample, 1, 4);
  s_FontMetaDataBuffer.FontPadding = std::clamp(s_FontMetaDataBuffer.FontPadding, 0, 16);
  s_FontMetaDataBuffer.FontCharset = std::clamp(s_FontMetaDataBuffer.FontCharset, 0, (int)FontCharset::Count - 1);

  // ---- Information (from the current bake, not the buffer) ----
  ImGui::Spacing();
  ImGui::SeparatorText("Information");
  ImGuiDraw::StaticString("Source File", s_FontMetaDataBuffer.SourceFilePath.generic_string());
  const glm::ivec2 atlasSize = font->GetAtlasSize();
  ImGuiDraw::StaticString("Atlas Size", std::to_string(atlasSize.x) + " x " + std::to_string(atlasSize.y));
  ImGuiDraw::StaticInt("Glyphs", font->GetGlyphCount());
  char metrics[96];
  std::snprintf(metrics, sizeof(metrics), "%.1f / %.1f / %.1f", font->GetAscent(), font->GetDescent(),
                font->GetLineHeight());
  ImGuiDraw::StaticString("Asc / Desc / Line", metrics);

  if (font->GetMissingCodepointCount() > 0)
    ImGui::TextColored(EditorTheme::Warning, "%d characters in the charset aren't in this font.",
                       font->GetMissingCodepointCount());

  // ---- Preview ----
  ImGui::Spacing();
  ImGui::SeparatorText("Preview");
  ImGuiDraw::TextEdit("Sample", s_SampleText);
  ImGuiDraw::Vec1("Sample Size", s_SampleSize, 1.0f, 6.0f, 128.0f);
  s_SampleSize = std::clamp(s_SampleSize, 6.0f, 128.0f);
  ImGuiDraw::CheckBox("Light Background", s_SampleOnLight);

  // The atlas is white with coverage in alpha, so give it a backdrop that keeps it readable.
  const ImU32 backdrop = s_SampleOnLight ? IM_COL32(235, 235, 235, 255) : IM_COL32(24, 24, 28, 255);
  const ImU32 ink = s_SampleOnLight ? IM_COL32(20, 20, 20, 255) : IM_COL32(255, 255, 255, 255);
  const ImVec2 pad(6.0f, 6.0f);
  ImDrawList *dl = ImGui::GetWindowDrawList();

  {
    // Background first: split the draw list so it lands under the glyphs drawn after it.
    dl->ChannelsSplit(2);
    dl->ChannelsSetCurrent(1);
    const ImVec2 start = ImGui::GetCursorScreenPos();
    ImGui::SetCursorScreenPos(ImVec2(start.x + pad.x, start.y + pad.y));
    ImGui::PushClipRect(start, ImVec2(start.x + ImGui::GetContentRegionAvail().x, start.y + 4096.0f), true);
    ImGui::BeginGroup();
    const float h = DrawFontSample(*font, s_SampleText, s_SampleSize, ink);
    ImGui::EndGroup();
    ImGui::PopClipRect();
    dl->ChannelsSetCurrent(0);
    const ImVec2 end(start.x + ImGui::GetContentRegionAvail().x, start.y + h + pad.y * 2.0f);
    dl->AddRectFilled(start, end, backdrop, 4.0f);
    dl->ChannelsMerge();
    ImGui::SetCursorScreenPos(ImVec2(start.x, end.y));
    ImGui::Dummy(ImVec2(0.0f, ImGui::GetStyle().ItemSpacing.y));
  }

  if (const Ref<Texture2D> &atlas = font->GetAtlasTexture(); atlas && atlasSize.x > 0 && atlasSize.y > 0) {
    if (ImGui::TreeNodeEx("Atlas Texture", ImGuiTreeNodeFlags_SpanAvailWidth)) {
      const float availWidth = ImGui::GetContentRegionAvail().x;
      const float previewWidth = std::clamp(availWidth, 64.0f, 384.0f);
      const ImVec2 imageSize(previewWidth, previewWidth * (float)atlasSize.y / (float)atlasSize.x);
      const float cursorX = ImGui::GetCursorPosX() + (availWidth - imageSize.x) * 0.5f;
      if (cursorX > ImGui::GetCursorPosX())
        ImGui::SetCursorPosX(cursorX);

      ImGui::ImageWithBg((ImTextureID)(uint64_t)atlas->GetImGuiTextureID(), imageSize, {0, 1}, {1, 0},
                         ImGui::ColorConvertU32ToFloat4(backdrop), ImGui::ColorConvertU32ToFloat4(ink));
      ImGui::TreePop();
    }
  }

  if (isEngineFont)
    return; // nothing to apply

  // ---- Dirty check, Revert / Apply ----
  const bool settingsChanged =
      (s_FontMetaDataBuffer.FontPixelSize != currentMetaData.FontPixelSize) ||
      (s_FontMetaDataBuffer.FontOversample != currentMetaData.FontOversample) ||
      (s_FontMetaDataBuffer.FontPadding != currentMetaData.FontPadding) ||
      (s_FontMetaDataBuffer.FontCharset != currentMetaData.FontCharset);
  const bool isDirty = settingsChanged || (s_FontMetaDataBuffer.AssetName != currentMetaData.AssetName);

  if (settingsChanged)
    ImGui::TextColored(EditorTheme::Warning, "Applying rebakes the font.");

  ImGui::Spacing();
  ImGui::Separator();
  ImGui::Spacing();

  float buttonWidth = 80.0f;
  float spacing = ImGui::GetStyle().ItemSpacing.x;
  float rightAlignX = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x - (buttonWidth * 2.0f + spacing);
  if (rightAlignX > ImGui::GetCursorPosX())
    ImGui::SetCursorPosX(rightAlignX);

  ImGui::BeginDisabled(!isDirty);
  if (ImGui::Button("Revert", ImVec2(buttonWidth, 0.0f))) {
    s_FontMetaDataBuffer = currentMetaData;
  }
  ImGui::SameLine();
  if (ImGui::Button("Apply", ImVec2(buttonWidth, 0.0f))) {
    const std::filesystem::path assetRoot = std::filesystem::absolute(Project::GetAssetDirectory());

    // Only the .catfontasset is renamed. The .ttf/.otf is the user's file and is left alone.
    if (!s_FontMetaDataBuffer.FilePath.empty() && !s_FontMetaDataBuffer.AssetName.empty()) {
      std::filesystem::path oldAssetAbs = std::filesystem::absolute(assetRoot / s_FontMetaDataBuffer.FilePath);
      std::filesystem::path newAssetAbs = oldAssetAbs.parent_path() / (s_FontMetaDataBuffer.AssetName + ".catfontasset");

      if (oldAssetAbs != newAssetAbs && std::filesystem::exists(oldAssetAbs) && !std::filesystem::exists(newAssetAbs)) {
        std::filesystem::rename(oldAssetAbs, newAssetAbs);
        s_FontMetaDataBuffer.FilePath = std::filesystem::relative(newAssetAbs, assetRoot);
      }
    }

    // Reimports, which rebakes with the new settings. A failed bake keeps the old font loaded.
    assetManager->ReloadAssetWithNewMetaData(handle, s_FontMetaDataBuffer);
    s_FontMetaDataBuffer = assetManager->GetMetaData(handle);
  }
  ImGui::EndDisabled();
}

template <typename T>
void InspectorPanel::DisplayAddComponentEntry(const std::string &entryName) {
  CE_PROFILE_FUNCTION();
  if (!m_EntitySelection.HasComponent<T>()) {
    if (ImGui::MenuItem(entryName.c_str())) {
      AddComponentWithDependencies<T>(m_EntitySelection);
      ImGui::CloseCurrentPopup();
    }
  }
}

template <typename T, typename O>
void InspectorPanel::DisplayAddComponentEntries(
    const std::string &entryOneName, const std::string &entryTwoName) {
  CE_PROFILE_FUNCTION();
  if (!m_EntitySelection.HasComponent<T>() &&
      !m_EntitySelection.HasComponent<O>()) {
    if (ImGui::MenuItem(entryOneName.c_str())) {
      AddComponentWithDependencies<T>(m_EntitySelection);
      ImGui::CloseCurrentPopup();
    }
    if (ImGui::MenuItem(entryTwoName.c_str())) {
      AddComponentWithDependencies<O>(m_EntitySelection);
      ImGui::CloseCurrentPopup();
    }
  }
}

void InspectorPanel::AddScriptByClass(const std::string &className) {
  CE_PROFILE_FUNCTION();
  // The same bookkeeping as picking the class in the script's own combo.
  ScriptComponent &sc = m_EntitySelection.AddScriptComponent();
  sc.ClassName = className;
  sc.ScriptID = Hash::GenerateFNVHash(className);
  auto &container = m_EntitySelection.GetComponent<ScriptComponentContainer>();
  container.LoadedScriptNames.push_back(className);
  container.EditDirty = true;
  m_Context->MarkDirty();
}

void InspectorPanel::DrawAddComponentPopup(bool isUI, bool hasWorld2D) {
  CE_PROFILE_FUNCTION();
  struct Entry {
    std::string Name;
    const char *Category;
    std::function<void()> Add;
  };
  std::vector<Entry> entries;
  Entity e = m_EntitySelection;

  // A component is offered when the entity lacks it (and the extra rule allows it).
  auto component = [&](auto tag, const char *name, const char *category, bool allowed = true) {
    using T = typename decltype(tag)::type;
    if (allowed && !e.HasComponent<T>())
      entries.push_back({name, category, [this] { AddComponentWithDependencies<T>(m_EntitySelection); }});
  };
  if (!isUI) {
    const bool noRenderer = !e.HasComponent<SpriteRendererComponent>() && !e.HasComponent<CircleRendererComponent>() &&
                            !e.HasComponent<MeshRendererComponent>();
    const bool noCollider = !e.HasComponent<BoxCollider2DComponent>() && !e.HasComponent<CircleCollider2DComponent>();
    component(std::type_identity<CameraComponent>{}, "Camera", "General");
    component(std::type_identity<SpriteRendererComponent>{}, "Sprite Renderer", "2D", noRenderer);
    component(std::type_identity<CircleRendererComponent>{}, "Circle Renderer", "2D", noRenderer);
    component(std::type_identity<Rigidbody2DComponent>{}, "Rigidbody 2D", "2D");
    component(std::type_identity<BoxCollider2DComponent>{}, "Box Collider 2D", "2D", noCollider);
    component(std::type_identity<CircleCollider2DComponent>{}, "Circle Collider 2D", "2D", noCollider);
    component(std::type_identity<MeshRendererComponent>{}, "Mesh Renderer", "3D", noRenderer);
    component(std::type_identity<DirectionalLightComponent>{}, "Directional Light", "3D");
    component(std::type_identity<PointLightComponent>{}, "Point Light", "3D");
    component(std::type_identity<SpotLightComponent>{}, "Spot Light", "3D");
    component(std::type_identity<Rigidbody3DComponent>{}, "Rigidbody 3D", "3D");
    component(std::type_identity<BoxCollider3DComponent>{}, "Box Collider 3D", "3D");
    component(std::type_identity<SphereCollider3DComponent>{}, "Sphere Collider 3D", "3D");
    component(std::type_identity<CapsuleCollider3DComponent>{}, "Capsule Collider 3D", "3D");
    component(std::type_identity<MeshCollider3DComponent>{}, "Mesh Collider 3D", "3D");
  }
  component(std::type_identity<AudioSourceComponent>{}, "Audio Source", "Audio");
  component(std::type_identity<AudioListenerComponent>{}, "Audio Listener", "Audio");
  component(std::type_identity<AnimatorComponent>{}, "Animator", "Animation");
  component(std::type_identity<NetworkObjectComponent>{}, "Network Object", "Network");
  if (!hasWorld2D)
    component(std::type_identity<AvatarComponent>{}, "Avatar", "Animation");
  if (!hasWorld2D) {
    component(std::type_identity<XRRigComponent>{}, "XR Rig", "XR");
    component(std::type_identity<XRGrabbableComponent>{}, "XR Grabbable", "XR");
    component(std::type_identity<XRGrabAnchorComponent>{}, "XR Grab Anchor", "XR");
    component(std::type_identity<XRLocomotionComponent>{}, "XR Locomotion", "XR");
    component(std::type_identity<XRUIPointerComponent>{}, "XR UI Pointer", "XR");
    component(std::type_identity<XRHandModelComponent>{}, "XR Hand Model", "XR");
    component(std::type_identity<XRAvatarComponent>{}, "XR Avatar", "XR");
  }
  if (!hasWorld2D) {
    component(std::type_identity<CanvasComponent>{}, "Canvas", "UI");
    component(std::type_identity<CanvasGroupComponent>{}, "Canvas Group", "UI");
    component(std::type_identity<GridLayoutComponent>{}, "Grid Layout", "UI");
    component(std::type_identity<PanelComponent>{}, "Panel", "UI");
    component(std::type_identity<TextComponent>{}, "Text", "UI");
    component(std::type_identity<SliderComponent>{}, "Slider", "UI");
    component(std::type_identity<DropdownComponent>{}, "Dropdown", "UI");
    component(std::type_identity<InputTextComponent>{}, "Input Text", "UI");
    component(std::type_identity<ButtonVisualComponent>{}, "Button", "UI");
    component(std::type_identity<SelectableComponent>{}, "Selectable", "UI");
    component(std::type_identity<EventSystemComponent>{}, "Event System", "UI");
  }

  // Script classes not already on the entity, by name.
  std::vector<std::string> loaded;
  if (e.HasComponent<ScriptComponentContainer>())
    for (const ScriptComponent &sc : e.GetComponent<ScriptComponentContainer>().Scripts)
      loaded.push_back(sc.ClassName); // (the scripts themselves, not a kept list of names)
  std::vector<std::string> scripts;
  for (auto &[_, cls] : ScriptEngine::GetMutable().GetScriptClasses()) {
    const std::string name = cls->GetClassName();
    if (std::find(loaded.begin(), loaded.end(), name) == loaded.end())
      scripts.push_back(name);
  }
  std::sort(scripts.begin(), scripts.end());
  for (const std::string &name : scripts)
    entries.push_back({name, "Scripts", [this, name] { AddScriptByClass(name); }});
  entries.push_back({"New Empty Script", "Scripts", [this] { m_EntitySelection.AddScriptComponent(); }});

  // Search box
  if (m_AddComponentFocus) {
    ImGui::SetKeyboardFocusHere();
    m_AddComponentFocus = false;
  }
  ImGui::SetNextItemWidth(-FLT_MIN);
  const bool enter = ImGui::InputTextWithHint("##Search", "Search components and scripts",
                                              &m_AddComponentSearch, ImGuiInputTextFlags_EnterReturnsTrue);
  ImGui::Separator();

  auto lower = [](std::string t) {
    std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return (char)std::tolower(c); });
    return t;
  };
  const std::string query = lower(m_AddComponentSearch);

  // Searching: the matches, best first (name starts with it, then contains it, then its category).
  std::vector<const Entry *> shown;
  if (!query.empty()) {
    std::vector<std::pair<int, const Entry *>> ranked;
    for (const Entry &entry : entries) {
      const std::string name = lower(entry.Name);
      const size_t at = name.find(query);
      const int rank = at == 0 ? 0 : at != std::string::npos ? 1 : lower(entry.Category).find(query) == 0 ? 2 : -1;
      if (rank >= 0)
        ranked.push_back({rank, &entry});
    }
    std::stable_sort(ranked.begin(), ranked.end(), [](auto &a, auto &b) { return a.first < b.first; });
    for (auto &[_, entry] : ranked)
      shown.push_back(entry);
  } else {
    for (const Entry &entry : entries)
      shown.push_back(&entry);
  }

  const Entry *chosen = nullptr;
  if (enter && !query.empty() && !shown.empty())
    chosen = shown.front();

  const float rowHeight = ImGui::GetTextLineHeightWithSpacing();
  const float listHeight = std::min(rowHeight * (float)(shown.size() + 4) + 8.0f, 360.0f);
  if (ImGui::BeginChild("##AddComponentList", ImVec2(0.0f, listHeight))) {
    if (shown.empty())
      ImGui::TextDisabled("No components or scripts match \"%s\"", m_AddComponentSearch.c_str());
    const char *category = nullptr;
    for (size_t i = 0; i < shown.size(); ++i) {
      const Entry &entry = *shown[i];
      if (query.empty() && (!category || std::strcmp(category, entry.Category) != 0)) {
        category = entry.Category; // grouped under headings while browsing
        ImGui::SeparatorText(category);
      }
      ImGui::PushID((int)i);
      // Entries sit indented under their heading (by more than two spaces' width).
      const float indent = query.empty() ? ImGui::GetFontSize() : 0.0f;
      if (indent > 0.0f)
        ImGui::Indent(indent);
      // While searching, the top match is highlighted: it's what Enter adds.
      if (ImGui::Selectable(entry.Name.c_str(), !query.empty() && i == 0))
        chosen = &entry;
      if (indent > 0.0f)
        ImGui::Unindent(indent);
      if (!query.empty()) {
        const float w = ImGui::CalcTextSize(entry.Category).x;
        ImGui::SameLine(ImGui::GetContentRegionMax().x - w);
        ImGui::TextDisabled("%s", entry.Category);
      }
      ImGui::PopID();
    }
  }
  ImGui::EndChild();

  if (chosen) {
    chosen->Add();
    ImGui::CloseCurrentPopup();
  }
}

void InspectorPanel::DisplayAddScriptComponent(const std::string &name) {
  CE_PROFILE_FUNCTION();
  if (ImGui::MenuItem(name.c_str())) {
    m_EntitySelection.AddScriptComponent();
    ImGui::CloseCurrentPopup();
  }
}

} // namespace CatEngine
