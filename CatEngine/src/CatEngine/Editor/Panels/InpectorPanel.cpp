#include "cepch.h" // IWYU pragma: keep
#include "InpectorPanel.h"

#include "AtlasEditorPanel.h"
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
#include "CatEngine/Project/Project.h"
#include "CatEngine/Renderer/Texture.h"

#include <imgui.h>
#include <imgui_internal.h>

namespace CatEngine {

// Texture2D handle field: shows the asset name, accepts dragged assets, has a clear button.
static bool DrawTextureHandleField(const char *label, AssetHandle &handle) {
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

  const bool hasClear = texture != 0;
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
  return e.HasComponent<T>() ? e.GetComponent<T>() : e.AddComponent<T>();
}

// Existing RectTransforms are never touched. A new one optionally starts out
// stretched to fill its parent, like the Create UI menu items do.
RectTransformComponent &EnsureRectTransform(Entity e, bool stretch) {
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
  if constexpr (std::is_same_v<T, CanvasComponent> ||
                std::is_same_v<T, CanvasGroupComponent> ||
                std::is_same_v<T, PanelComponent>) {
    EnsureRectTransform(e, /*stretch*/ true);
  } else if constexpr (std::is_same_v<T, ButtonVisualComponent>) {
    EnsureRectTransform(e, false);
    EnsureComponent<SelectableComponent>(e); // a button that can't be hovered or clicked is useless
  } else if constexpr (std::is_same_v<T, SelectableComponent> ||
                       std::is_same_v<T, TextComponent>) {
    EnsureRectTransform(e, false);
  } else if constexpr (std::is_same_v<T, SliderComponent> ||
                       std::is_same_v<T, DropdownComponent>) {
    EnsureRectTransform(e, false);
    EnsureComponent<SelectableComponent>(e); // focus, tinting and keyboard input come from it
  } else if constexpr (std::is_same_v<T, BoxCollider2DComponent> ||
                       std::is_same_v<T, CircleCollider2DComponent>) {
    EnsureComponent<Rigidbody2DComponent>(e); // colliders need a body to exist in the simulation
  }

  EnsureComponent<T>(e);
}

InspectorPanel::InspectorPanel(const Ref<Scene> &context)
    : m_Context(context) {}

void InspectorPanel::SetSceneContext(const Ref<Scene> &context) {
  m_EntitySelection = {};
  m_Context = context;
}

void InspectorPanel::OnImGuiRender(bool &isOpen) {
  ImGui::Begin("Inspector");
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
      if (auto hierarchy = PanelManager::Get().GetPanel<SceneHierarchyPanel>("SceneHierarchyPanel"))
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

      DrawComponents(m_EntitySelection, locked);

      if (!others.empty() && m_Context->GetEntityByUUID(m_EntitySelection.GetUUID()))
        SceneSnapshot::PropagateEdits(m_Context, before, SceneSnapshot::Capture(m_EntitySelection), others);


      const bool isUI = m_EntitySelection.HasComponent<RectTransformComponent>();
      const bool hasWorld2D =
        m_EntitySelection.HasComponent<CameraComponent>() ||
        m_EntitySelection.HasComponent<SpriteRendererComponent>() ||
        m_EntitySelection.HasComponent<CircleRendererComponent>() ||
        m_EntitySelection.HasComponent<Rigidbody2DComponent>() ||
        m_EntitySelection.HasComponent<BoxCollider2DComponent>() ||
        m_EntitySelection.HasComponent<CircleCollider2DComponent>();

      float lineHeight =
        GImGui->Font->LegacySize + GImGui->Style.FramePadding.y * 2.0f;

      float buttonSize = contentRegionAvailable.x / 2.f;
      ImGui::SetCursorPosX(buttonSize - (buttonSize / 2.f));
      if (ImGui::Button("Add Component",
                        ImVec2{contentRegionAvailable.x / 2.f, lineHeight}))
        ImGui::OpenPopup("AddComponent");

      if (ImGui::BeginPopup("AddComponent")) {
        if (!isUI) {
          DisplayAddComponentEntry<CameraComponent>("Camera Component");

          if (ImGui::TreeNodeEx("2D Components", treeNodeFlags)) {
            DisplayAddComponentEntries<SpriteRendererComponent,
              CircleRendererComponent>(
                "Sprite Renderer Component", "Circle Renderer Component");
            DisplayAddComponentEntry<Rigidbody2DComponent>("Rigidbody 2D");
            DisplayAddComponentEntries<BoxCollider2DComponent,
              CircleCollider2DComponent>(
                "Box Collider 2D", "Circle Collider 2D");
            ImGui::TreePop();
          }
        }

        if (!hasWorld2D) {
          if (ImGui::TreeNodeEx("UI", treeNodeFlags)) {
            DisplayAddComponentEntry<CanvasComponent>("Canvas");
            DisplayAddComponentEntry<CanvasGroupComponent>("Canvas Group");
            DisplayAddComponentEntry<PanelComponent>("Panel");
            DisplayAddComponentEntry<TextComponent>("Text");
            DisplayAddComponentEntry<SliderComponent>("Slider");
            DisplayAddComponentEntry<DropdownComponent>("Dropdown");
            DisplayAddComponentEntry<ButtonVisualComponent>("Button");
            DisplayAddComponentEntry<SelectableComponent>("Selectable");
            DisplayAddComponentEntry<EventSystemComponent>("Event System");
            ImGui::TreePop();
          }
        }

        DisplayAddScriptComponent("Script");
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
  auto sceneHierarchy = PanelManager::Get().GetPanel<SceneHierarchyPanel>("SceneHierarchyPanel");
  m_EntitySelection = sceneHierarchy->GetSelectedEntity();
  m_AssetSelection = 0;
}

void InspectorPanel::SetAssetSelectionContext(AssetHandle handle) {
  m_EntitySelection = {};
  m_AssetSelection = handle;
}

void DrawEntityOverrideTreeRecursive(Scene *scene, Entity current, bool isRoot, const std::unordered_map<UUID, std::vector<std::string>> &dirtyMap) {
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
    ImGui::SameLine(0.0f, 6.0f);
    char layerBuffer[256] = {};
    std::snprintf(layerBuffer, sizeof(layerBuffer), "%s", layerComponent.Layer.c_str());
    ImGui::SetNextItemWidth(-1.0f);
    if (ImGui::InputText("##L", layerBuffer, sizeof(layerBuffer))) {
      layerComponent.Layer = layerBuffer;
      layerComponent.EditDirty = true;
      if (PrefabManager::TracksOverrides(selection))
        layerComponent.PrefabDirty = true;
    }

    ImGui::EndTable();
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
  const auto &asset =
      Project::GetActive()->GetEditorAssetManager()->GetAsset(handle);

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
    default:
      break;
  }
}

void InspectorPanel::DrawSceneAsset(const Ref<Asset> &asset, const AssetHandle &handle) {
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
      ImGui::Image((ImTextureID)(uint64_t)(textureAsset->GetRendererID()), imageSize, {0,1}, {1,0});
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

    ImGui::Image((ImTextureID)(uint64_t)texture->GetRendererID(), imageSize, {0, 1}, {1, 0});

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

    if (s_AtlasMetaDataBuffer.RootTexture != texture->GetAssetHandle()) {
      atlas->SetTexture(s_AtlasMetaDataBuffer.RootTexture);
      AtlasSerializer::Serialize(assetRoot / s_AtlasMetaDataBuffer.SourceFilePath, atlas);
    }

    assetManager->ReloadAssetWithNewMetaData(handle, s_AtlasMetaDataBuffer);
    s_AtlasMetaDataBuffer = assetManager->GetMetaData(handle);
  }
  ImGui::EndDisabled();
}

void InspectorPanel::DrawPrefabAsset(const Ref<Asset> &asset, const AssetHandle &handle) {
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
  const Ref<Texture2D> &atlas = font.GetAtlasTexture();
  if (!atlas)
    return 0.0f;

  const float scale = font.ScaleFor(drawnSize);
  const float lineHeight = font.GetLineHeight() * scale;
  const float availWidth = ImGui::GetContentRegionAvail().x;
  const ImVec2 origin = ImGui::GetCursorScreenPos();
  ImDrawList *dl = ImGui::GetWindowDrawList();
  const ImTextureID tex = (ImTextureID)(uint64_t)atlas->GetRendererID();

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

      ImGui::ImageWithBg((ImTextureID)(uint64_t)atlas->GetRendererID(), imageSize, {0, 1}, {1, 0},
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

void InspectorPanel::DisplayAddScriptComponent(const std::string &name) {
  if (ImGui::MenuItem(name.c_str())) {
    m_EntitySelection.AddScriptComponent();
    ImGui::CloseCurrentPopup();
  }
}

} // namespace CatEngine
