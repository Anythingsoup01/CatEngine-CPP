#include "cepch.h" // IWYU pragma: keep
#include "CatEngine/Scripting/EditorScripting.h"

#include "DrawComponents.h"
#include "CatEngine/Audio/AudioEngine.h"
#include "CatEngine/Animation/AnimatorController.h"
#include "AnimatorPanel.h"
#include "CatEngine/Project/Project.h"
#include "CatEngine/Editor/EditorExtensions.h"
#include "CatEngine/Renderer/Mesh.h"

#include "CatEngine/AssetManager/AssetManager.h"
#include "CatEngine/AssetManager/Assets/TextureAtlas/TextureAtlas.h"
#include "CatEngine/AssetManager/EditorAssetManager.h"
#include "CatEngine/Core/Hash.h"
#include "CatEngine/Editor/ImGui/CEImGui.h"
#include "CatEngine/Renderer/Texture.h"
#include "CatEngine/Scripting/ScriptEngine.h"
#include "CatEngine/Scripting/ScriptRequirements.h"
#include "CatEngine/Scene/UI/UIEventInvoker.h"
#include "CatEngine/Prefab/PrefabManager.h"

#include <imgui.h>

namespace CatEngine {

// Does `entity` fit a script field of this type? Object fields take any entity; component-typed
// fields (Text, Slider...) only entities that have that component.
static bool EntityFitsField(Entity entity, DataType type) {
  CE_PROFILE_FUNCTION();
  if (!entity)
    return false;
  switch (type) {
#define CE_SCRIPT_COMPONENT_FITS(Name, Component)                                                  \
  case DataType::Name:                                                                             \
    return entity.HasComponent<Component>();
    CE_SCRIPT_COMPONENT_TYPES(CE_SCRIPT_COMPONENT_FITS)
#undef CE_SCRIPT_COMPONENT_FITS
  default:
    return true;
  }
}

// A Hierarchy drag accepted only if the entity fits: anything else isn't even highlighted.
static const ImGuiPayload *AcceptEntityPayload(const Ref<Scene> &context, DataType type) {
  CE_PROFILE_FUNCTION();
  const ImGuiPayload *peek = ImGui::GetDragDropPayload();
  if (!peek || !peek->IsDataType("SCENE_HIERARCHY_ITEM") || !context)
    return nullptr;
  if (!EntityFitsField(context->GetEntityByUUID(*(UUID *)peek->Data), type))
    return nullptr;
  return ImGui::AcceptDragDropPayload("SCENE_HIERARCHY_ITEM");
}

struct ComponentHeaderResult {
  bool Open = false;
  bool Reset = false;
  bool Remove = false;
  bool Revert = false; // "Revert to Prefab"
  int Extra = -1;      // index into s_HeaderExtraItems that was chosen
};

// Extra entries for the next DrawComponentHeader's menu (scripts' CE_CONTEXT_MENU actions).
static const std::vector<std::string> *s_HeaderExtraItems = nullptr;
// The script holding the component being drawn in place (its Required(...)): "" if none.
static std::string s_HeaderRequiredBy;

// ---- Component reordering ----
// DrawComponentsHelper sets the key of the component being drawn; its header becomes a drag
// source and a drop target, and the settings menu gets Move Up/Down. Requests are applied after
// the whole inspector is drawn, so nothing is reordered mid-loop.
namespace {

// Editor::Options("A|B|C"): an int field shown as a dropdown, the int being the option's index.
// Draws it when the field has options (returning true on a change); false and nothing drawn else.
static bool DrawOptionsField(const std::string &label, const ScriptFieldSettings &settings, int32_t &value) {
  if (settings.Options.empty())
    return false;
  std::vector<const char *> list;
  for (const std::string &o : settings.Options)
    list.push_back(o.c_str());
  int selection = std::clamp((int)value, 0, (int)list.size() - 1);
  if (!ImGuiDraw::Combo(label, selection, list) || selection == value)
    return false;
  value = selection;
  return true;
}

// Editor::MaxLength(n): at most n characters (UTF-8 aware, so a character is never cut in half).
void ClampToMaxLength(std::string &text, int maxCharacters) {
  CE_PROFILE_FUNCTION();
  if (maxCharacters <= 0)
    return;
  int characters = 0;
  for (size_t i = 0; i < text.size(); ++i) {
    if (((unsigned char)text[i] & 0xC0) == 0x80)
      continue; // a continuation byte
    if (characters++ == maxCharacters) {
      text.resize(i);
      return;
    }
  }
}
const char *s_DrawingComponentKey = nullptr;
bool s_DrawingCanMoveUp = false, s_DrawingCanMoveDown = false;
struct ReorderRequest {
  std::string Moving;     // key being moved
  std::string Target;     // key it is dropped on ("" with Step for Move Up/Down)
  bool After = false;     // drop below the target instead of above
  int Step = 0;           // -1 / +1 for Move Up / Move Down
} s_Reorder;
constexpr const char *kComponentPayload = "CE_COMPONENT_REORDER";

// A settings-menu row: padded from the left, text centred vertically, optional danger colour.
bool MenuRow(const char *label, bool enabled = true, bool danger = false) {
  CE_PROFILE_FUNCTION();
  const float height = ImGui::GetFrameHeight() + 2.0f;
  const ImVec2 pos = ImGui::GetCursorScreenPos();
  ImGui::BeginDisabled(!enabled);
  const bool clicked = ImGui::Selectable((std::string("##") + label).c_str(), false, 0, ImVec2(0.0f, height));
  ImGui::EndDisabled();
  const ImVec2 ts = ImGui::CalcTextSize(label);
  ImVec4 color = danger ? EditorTheme::Error : EditorTheme::Text;
  if (!enabled)
    color = EditorTheme::TextDisabled;
  ImGui::GetWindowDrawList()->AddText(ImVec2(pos.x + 10.0f, pos.y + (height - ts.y) * 0.5f),
                                      ImGui::GetColorU32(color), label);
  return clicked && enabled;
}
} // namespace

// Same header style as the other drawers: framed tree node, dirty markers,
// and a ":" settings popup with Reset / Remove.
ComponentHeaderResult DrawComponentHeader(const char *name, size_t typeHash,
                                          bool prefabDirty, bool editDirty,
                                          bool showPrefabDirty, bool removable = true,
                                          bool canRevert = false) {
  CE_PROFILE_FUNCTION();
  const ImGuiTreeNodeFlags flags =
      ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_Framed |
      ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_AllowItemOverlap |
      ImGuiTreeNodeFlags_FramePadding;

  // Taller than a field row, label padded in from the arrow; ImGui centres the text vertically
  // in a framed node.
  ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2{10.0f, 6.0f});
  ImGui::PushStyleColor(ImGuiCol_Header, EditorTheme::Header);
  ImGui::PushStyleColor(ImGuiCol_HeaderHovered, EditorTheme::HeaderHovered);
  ImGui::PushStyleColor(ImGuiCol_HeaderActive, EditorTheme::HeaderActive);

  std::string label = name;
  if (prefabDirty && showPrefabDirty)
    label += "  P";
  if (editDirty)
    label += " *";

  ComponentHeaderResult result;
  result.Open = ImGui::TreeNodeEx(reinterpret_cast<void *>(typeHash), flags, "%s", label.c_str());
  const ImVec2 headerMin = ImGui::GetItemRectMin(), headerMax = ImGui::GetItemRectMax();
  const float headerHeight = headerMax.y - headerMin.y;

  ImGui::PopStyleColor(3);
  ImGui::PopStyleVar();

  // Reordering: drag this header onto another component's header.
  if (s_DrawingComponentKey) {
    if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceNoHoldToOpenOthers)) {
      ImGui::SetDragDropPayload(kComponentPayload, s_DrawingComponentKey, std::strlen(s_DrawingComponentKey) + 1);
      ImGui::Text("Move %s", name);
      ImGui::EndDragDropSource();
    }
    if (ImGui::BeginDragDropTarget()) {
      // Top half drops above this component, bottom half below; a line shows where.
      const bool after = ImGui::GetMousePos().y > (headerMin.y + headerMax.y) * 0.5f;
      if (const ImGuiPayload *p = ImGui::AcceptDragDropPayload(kComponentPayload, ImGuiDragDropFlags_AcceptNoDrawDefaultRect)) {
        const char *moving = static_cast<const char *>(p->Data);
        if (std::strcmp(moving, s_DrawingComponentKey) != 0)
          s_Reorder = {moving, s_DrawingComponentKey, after, 0};
      }
      if (const ImGuiPayload *p = ImGui::GetDragDropPayload(); p && p->IsDataType(kComponentPayload)) {
        const float y = after ? headerMax.y + 1.0f : headerMin.y - 1.0f;
        ImGui::GetWindowDrawList()->AddLine(ImVec2(headerMin.x, y), ImVec2(headerMax.x, y),
                                            ImGui::GetColorU32(EditorTheme::Accent), 2.0f);
      }
      ImGui::EndDragDropTarget();
    }
  }

  // The settings button: a three-dot "kebab", the full header height, centred on its dots.
  const float buttonW = headerHeight;
  ImGui::SameLine(ImGui::GetWindowContentRegionMax().x - buttonW);
  ImGui::SetCursorScreenPos(ImVec2(ImGui::GetCursorScreenPos().x, headerMin.y));
  const std::string buttonID = std::string("##") + name + "Settings";
  const std::string popupID = std::string(name) + "SettingsPopup";
  if (ImGui::InvisibleButton(buttonID.c_str(), ImVec2(buttonW, headerHeight)))
    ImGui::OpenPopup(popupID.c_str());
  {
    const ImVec2 bmin = ImGui::GetItemRectMin(), bmax = ImGui::GetItemRectMax();
    ImDrawList *dl = ImGui::GetWindowDrawList();
    if (ImGui::IsItemHovered() || ImGui::IsPopupOpen(popupID.c_str()))
      dl->AddRectFilled(ImVec2(bmin.x + 3, bmin.y + 3), ImVec2(bmax.x - 3, bmax.y - 3),
                        ImGui::GetColorU32(ImGui::IsItemActive() ? EditorTheme::IconActive : EditorTheme::IconHovered),
                        ImGui::GetStyle().FrameRounding);
    const ImVec2 c((bmin.x + bmax.x) * 0.5f, (bmin.y + bmax.y) * 0.5f);
    const float gap = std::max(3.5f, headerHeight * 0.16f);
    const ImU32 dot = ImGui::GetColorU32(EditorTheme::TextLabel);
    for (int i = -1; i <= 1; ++i)
      dl->AddCircleFilled(ImVec2(c.x, c.y + gap * (float)i), 1.6f, dot, 8);
  }
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Component settings");

  ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(4.0f, 4.0f));
  ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(4.0f, 1.0f));
  if (ImGui::BeginPopup(popupID.c_str())) {
    ImGui::SetNextItemWidth(170.0f);
    ImGui::Dummy(ImVec2(170.0f, 0.0f)); // minimum menu width
    if (canRevert && MenuRow("Revert to Prefab"))
      result.Revert = true;
    if (MenuRow("Reset"))
      result.Reset = true;
    if (s_HeaderExtraItems && !s_HeaderExtraItems->empty()) {
      ImGui::Separator();
      for (size_t i = 0; i < s_HeaderExtraItems->size(); ++i)
        if (MenuRow((*s_HeaderExtraItems)[i].c_str()))
          result.Extra = (int)i;
    }
    if (s_DrawingComponentKey) {
      ImGui::Separator();
      if (MenuRow("Move Up", s_DrawingCanMoveUp))
        s_Reorder = {s_DrawingComponentKey, "", false, -1};
      if (MenuRow("Move Down", s_DrawingCanMoveDown))
        s_Reorder = {s_DrawingComponentKey, "", false, +1};
    }
    if (removable) {
      ImGui::Separator();
      const bool required = !s_HeaderRequiredBy.empty();
      if (MenuRow("Remove Component", !required, true) && !required)
        result.Remove = true;
      if (required && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("Required by %s: remove that script (or the name from its Required) first",
                          s_HeaderRequiredBy.c_str());
    }
    if (result.Revert || result.Reset || result.Remove || result.Extra >= 0 || !s_Reorder.Moving.empty())
      ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
  }
  ImGui::PopStyleVar(2);

  // Back below the header for whatever comes next.
  ImGui::SetCursorScreenPos(ImVec2(headerMin.x, headerMax.y + ImGui::GetStyle().ItemSpacing.y));
  ImGui::Dummy(ImVec2(0.0f, 0.0f));
  return result;
}

// Whether the component differs from the prefab in a way "Revert to Prefab" can undo: it was
// edited (PrefabDirty), or it was added on the instance and the prefab doesn't have it.
template <typename T>
bool CanRevertToPrefab(Entity selection, const T &component) {
  CE_PROFILE_FUNCTION();
  constexpr bool placement = std::is_same_v<T, TransformComponent> || std::is_same_v<T, RectTransformComponent>;
  if (!PrefabManager::TracksOverride(selection, placement))
    return false;
  // Nothing to go back to if the prefab (or this entity's place in it) can't be found.
  Entity source = PrefabManager::FindPrefabCounterpart(selection);
  return source && (component.PrefabDirty || !source.HasComponent<T>());
}

// Copies the prefab's version of the component back onto the instance entity, or removes it
// if the prefab doesn't have one. Invalidates references to the component.
template <typename T>
void RevertComponentToPrefab(Entity selection) {
  CE_PROFILE_FUNCTION();
  Entity source = PrefabManager::FindPrefabCounterpart(selection);
  if (source && source.HasComponent<T>()) {
    T &component = selection.AddOrReplaceComponent<T>(source.GetComponent<T>());
    component.PrefabDirty = false;
    component.EditDirty = true; // the scene changed and needs saving
    if constexpr (std::is_same_v<T, ButtonVisualComponent>) {
      // The prefab's event targets are its own entities; point them at this instance's.
      Scene *scene = selection.GetScene();
      Entity instanceRoot = selection;
      while (instanceRoot && !instanceRoot.HasComponent<PrefabLinkComponent>())
        instanceRoot = scene->GetEntityByUUID(instanceRoot.GetComponent<RelationshipComponent>().Parent);
      Scene *prefabScene = source.GetScene();
      if (instanceRoot && !prefabScene->GetRootEntities().empty()) {
        std::unordered_map<UUID, UUID> remap;
        UIEvents::BuildHierarchyMap(prefabScene->GetEntityByUUID(prefabScene->GetRootEntities()[0]), instanceRoot, remap);
        UIEvents::RemapTargets(selection, remap);
      }
    }
  } else if (source && selection.HasComponent<T>()) {
    selection.RemoveComponent<T>(); // added on the instance only
  }
  selection.GetScene()->MarkDirty();
}

template <typename T>
ComponentHeaderResult BeginComponent(Entity selection, const char *name, T &component,
                                     bool &edited, bool removable = true) {
  CE_PROFILE_FUNCTION();
  s_HeaderRequiredBy = ScriptRequirements::RequiredBy<T>(selection);
  auto header = DrawComponentHeader(name, typeid(T).hash_code(), component.PrefabDirty,
                                    component.EditDirty, PrefabManager::TracksOverrides(selection), removable,
                                    CanRevertToPrefab(selection, component));
  if (!s_HeaderRequiredBy.empty()) {
    header.Remove = false; // (held in place by a script's Required)
    // Reverting to a prefab without it would remove it too.
    if (header.Revert) {
      Entity source = PrefabManager::FindPrefabCounterpart(selection);
      header.Revert = source && source.HasComponent<T>();
    }
  }
  s_HeaderRequiredBy.clear();
  if (header.Reset) {
    component = T();
    edited = true;
  }
  return header;
}

// Returns true when the user interacted with the component this frame
// (edited a field, reset it, or removed it).
template <typename T>
bool FinishComponent(Entity selection, T &component, bool edited,
                     const ComponentHeaderResult &header, const char *deletedName) {
  CE_PROFILE_FUNCTION();
  const bool interacted = edited || header.Remove || header.Revert;
  if (header.Revert) {
    RevertComponentToPrefab<T>(selection); // invalidates `component`; wins over this frame's edits
    return true;
  }
  if (edited)
    MarkComponentEdited(selection, component);
  if (header.Remove)
    RemoveComponentTracked<T>(selection, deletedName); // invalidates `component`
  return interacted;
}

template <typename T>
void MarkComponentEdited(Entity selection, T &component) {
  CE_PROFILE_FUNCTION();
  component.EditDirty = true;
  constexpr bool placement = std::is_same_v<T, TransformComponent> || std::is_same_v<T, RectTransformComponent>;
  if (PrefabManager::TracksOverride(selection, placement))
    component.PrefabDirty = true;
}

template <typename T>
void RemoveComponentTracked(Entity selection, const char *deletedName) {
  CE_PROFILE_FUNCTION();
  selection.RemoveComponent<T>();
  selection.GetComponent<ObjectStateComponent>().DeletedComponents.push_back(deletedName);
}

bool DrawEnumCombo(const char *label, int &selection, const std::vector<const char *> &list) {
  CE_PROFILE_FUNCTION();
  bool changed = false;

  if (ImGuiDraw::Combo(label, selection, list)) {
    changed = true;
  }
  return changed;
}

// Texture slot with asset drag-and-drop and a clear button.
// Same behavior as the sprite renderer's slot.
bool DrawTextureSlot(const char *label, AssetHandle &texture, AssetHandle &atlas, std::string &region) {
  CE_PROFILE_FUNCTION();
  auto am = Project::GetActive()->GetEditorAssetManager();
  bool changed = false;

  // Display name: "Atlas / Region", else the texture name, else None.
  std::string name = "None";
  if (atlas != 0 && !region.empty() && am->IsAssetHandleValid(atlas)) {
    name = am->GetMetaData(atlas).AssetName + " / " + region;
  } else if (texture != 0 && am->IsAssetHandleValid(texture) &&
             am->GetAssetType(texture) == AssetType::Texture2D) {
    const auto &md = am->GetMetaData(texture);
    name = md.AssetName.empty() ? md.FilePath.stem().string() : md.AssetName;
  }

  ImGui::PushID(label);
  ImGui::BeginGroup();
  ImGuiDraw::PropertyLabel(label);

  const bool hasValue = texture != 0 || (atlas != 0 && !region.empty());
  const float clearW = hasValue ? (ImGui::GetFrameHeight() + 4.0f) : 0.0f;
  const float fieldW = glm::max<float>(80.0f, ImGui::GetContentRegionAvail().x - clearW);

  ImGui::PushStyleColor(ImGuiCol_Button, EditorTheme::Field);
  ImGui::PushStyleColor(ImGuiCol_ButtonHovered, EditorTheme::FieldHovered);
  ImGui::PushStyleColor(ImGuiCol_ButtonActive, EditorTheme::FieldActive);
  ImGui::Button((name + "##Slot").c_str(), ImVec2(fieldW, 0.0f));
  ImGui::PopStyleColor(3);

  if (ImGui::BeginDragDropTarget()) {
    // A single atlas region.
    if (const ImGuiPayload *p = ImGui::AcceptDragDropPayload(kAtlasRegionPayload)) {
      if (p->DataSize == sizeof(AtlasRegionPayload)) {
        const auto *data = static_cast<const AtlasRegionPayload *>(p->Data);
        const AssetHandle a = data->Atlas;
        if (am->IsAssetHandleValid(a) && am->GetAssetType(a) == AssetType::TextureAtlas) {
          auto atlasAsset = std::static_pointer_cast<TextureAtlas>(am->GetAsset(a));
          if (atlasAsset && atlasAsset->Find(data->Name)) { // region must still exist
            atlas = a;
            region = data->Name;
            changed = true;
          }
        }
      }
    }

    // A whole texture asset (existing behaviour). It clears any region.
    if (const ImGuiPayload *p = ImGui::AcceptDragDropPayload("ASSET_BROWSER_ITEM")) {
      const char *raw = static_cast<const char *>(p->Data);
      size_t len = static_cast<size_t>(p->DataSize);
      if (len > 0 && raw[len - 1] == '\0')
        --len;
      std::string_view sv(raw, len);
      uint64_t parsed = 0;
      auto [ptr, ec] = std::from_chars(sv.data(), sv.data() + sv.size(), parsed);

      if (ec == std::errc() && ptr == sv.data() + sv.size() && am->IsAssetHandleValid(parsed)) {
        const AssetHandle dropped = parsed;
        const AssetType type = am->GetAssetType(dropped);
        if (type == AssetType::Texture2D) {
          texture = dropped;
          atlas = 0;
          region.clear();
          changed = true;
        } else {
          CE_API_WARN("Cannot explicitly convert {0} to a sprite", AssetTypeToString(type));
        }
      }
    }
    ImGui::EndDragDropTarget();
  }

  const SpriteFrame f = ResolveSpriteFrame(texture, atlas, region);
  if (f.Texture) {
    if (ImGui::BeginItemTooltip()) {
      float image_width = 64.0f;
      float image_height = 64.0f;

      // 2. Calculate available width inside the tooltip
      float avail_width = ImGui::GetContentRegionAvail().x;

      // 3. Offset the cursor if there is extra horizontal room
      if (avail_width > image_width) {
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + (avail_width - image_width) * 0.5f);
      }

      ImGui::Image((ImTextureID)(uint64_t)(f.Texture->GetImGuiTextureID()), {image_width, image_height}, ImVec2(f.UVMin.x, f.UVMax.y), ImVec2(f.UVMax.x, f.UVMin.y));
      ImGui::Text("Preview 64x64");

      ImGui::EndTooltip();
    }
  }


  if (hasValue) {
    ImGui::SameLine(0.0f, 4.0f);
    if (ImGui::Button("x##Clear", ImVec2(ImGui::GetFrameHeight(), 0.0f))) {
      texture = 0;
      atlas = 0;
      region.clear();
      changed = true;
    }
  }
  ImGui::EndGroup();
  ImGui::PopID();
  return changed;
}


// True if any drawer reported an interaction. |= (not ||) so every drawer still runs.
// Every reorderable drawer, in the default order. The key is what ObjectStateComponent saves.
struct ComponentDrawer {
  const char *Key;
  bool (*Draw)(Entity);
  bool (*Has)(Entity);
};
template <typename T> bool HasComponentOf(Entity e) { CE_PROFILE_FUNCTION(); return e.HasComponent<T>(); }

static const std::vector<ComponentDrawer> &ComponentDrawers() {
  CE_PROFILE_FUNCTION();
  static const std::vector<ComponentDrawer> s_Drawers = {
      {"Canvas", DrawCanvasComponent, HasComponentOf<CanvasComponent>},
      {"CanvasGroup", DrawCanvasGroupComponent, HasComponentOf<CanvasGroupComponent>},
      {"GridLayout", DrawGridLayoutComponent, HasComponentOf<GridLayoutComponent>},
      {"AudioSource", DrawAudioSourceComponent, HasComponentOf<AudioSourceComponent>},
      {"AudioListener", DrawAudioListenerComponent, HasComponentOf<AudioListenerComponent>},
      {"Animator", DrawAnimatorComponent, HasComponentOf<AnimatorComponent>},
      {"NetworkObject", DrawNetworkObjectComponent, HasComponentOf<NetworkObjectComponent>},
      {"Avatar", DrawAvatarComponent, HasComponentOf<AvatarComponent>},
      {"XRRig", DrawXRRigComponent, HasComponentOf<XRRigComponent>},
      {"XRGrabbable", DrawXRGrabbableComponent, HasComponentOf<XRGrabbableComponent>},
      {"XRGrabAnchor", DrawXRGrabAnchorComponent, HasComponentOf<XRGrabAnchorComponent>},
      {"XRLocomotion", DrawXRLocomotionComponent, HasComponentOf<XRLocomotionComponent>},
      {"XRUIPointer", DrawXRUIPointerComponent, HasComponentOf<XRUIPointerComponent>},
      {"XRHandModel", DrawXRHandModelComponent, HasComponentOf<XRHandModelComponent>},
      {"XRAvatar", DrawXRAvatarComponent, HasComponentOf<XRAvatarComponent>},
      {"Panel", DrawPanelComponent, HasComponentOf<PanelComponent>},
      {"Text", DrawTextComponent, HasComponentOf<TextComponent>},
      {"Slider", DrawSliderComponent, HasComponentOf<SliderComponent>},
      {"Dropdown", DrawDropdownComponent, HasComponentOf<DropdownComponent>},
      {"InputText", DrawInputTextComponent, HasComponentOf<InputTextComponent>},
      {"Button", DrawButtonComponent, HasComponentOf<ButtonVisualComponent>},
      {"Selectable", DrawSelectableComponent, HasComponentOf<SelectableComponent>},
      {"EventSystem", DrawEventListenerComponent, HasComponentOf<EventSystemComponent>},
      {"SpriteRenderer", DrawSpriteRendererComponent, HasComponentOf<SpriteRendererComponent>},
      {"CircleRenderer", DrawCircleRendererComponent, HasComponentOf<CircleRendererComponent>},
      {"MeshRenderer", DrawMeshRendererComponent, HasComponentOf<MeshRendererComponent>},
      {"DirectionalLight", DrawDirectionalLightComponent, HasComponentOf<DirectionalLightComponent>},
      {"PointLight", DrawPointLightComponent, HasComponentOf<PointLightComponent>},
      {"SpotLight", DrawSpotLightComponent, HasComponentOf<SpotLightComponent>},
      {"Camera", DrawCameraComponent, HasComponentOf<CameraComponent>},
      {"Rigidbody2D", DrawRigidbody2DComponent, HasComponentOf<Rigidbody2DComponent>},
      {"BoxCollider2D", DrawBoxCollider2DComponent, HasComponentOf<BoxCollider2DComponent>},
      {"CircleCollider2D", DrawCircleCollider2DComponent, HasComponentOf<CircleCollider2DComponent>},
      {"Rigidbody3D", DrawRigidbody3DComponent, HasComponentOf<Rigidbody3DComponent>},
      {"BoxCollider3D", DrawBoxCollider3DComponent, HasComponentOf<BoxCollider3DComponent>},
      {"SphereCollider3D", DrawSphereCollider3DComponent, HasComponentOf<SphereCollider3DComponent>},
      {"CapsuleCollider3D", DrawCapsuleCollider3DComponent, HasComponentOf<CapsuleCollider3DComponent>},
      {"MeshCollider3D", DrawMeshCollider3DComponent, HasComponentOf<MeshCollider3DComponent>},
      {"Scripts", DrawScriptComponent, HasComponentOf<ScriptComponentContainer>},
  };
  return s_Drawers;
}

// The entity's components in inspector order: its saved order first, then anything not in it
// (new components, or no order saved yet) in the default order.
static std::vector<const ComponentDrawer *> OrderedDrawers(Entity e) {
  CE_PROFILE_FUNCTION();
  const auto &all = ComponentDrawers();
  const auto &saved = e.GetComponent<ObjectStateComponent>().ComponentOrder;
  std::vector<const ComponentDrawer *> out;
  for (const std::string &key : saved)
    for (const auto &d : all)
      if (key == d.Key && d.Has(e) && std::find(out.begin(), out.end(), &d) == out.end())
        out.push_back(&d);
  for (const auto &d : all)
    if (d.Has(e) && std::find(out.begin(), out.end(), &d) == out.end())
      out.push_back(&d);
  return out;
}

static void ApplyReorder(Entity e, const std::vector<const ComponentDrawer *> &shown) {
  CE_PROFILE_FUNCTION();
  std::vector<std::string> order;
  for (const ComponentDrawer *d : shown)
    order.push_back(d->Key);

  auto from = std::find(order.begin(), order.end(), s_Reorder.Moving);
  if (from == order.end())
    return;
  const std::string moving = *from;
  int index = (int)(from - order.begin());

  if (s_Reorder.Step != 0) {
    const int to = index + s_Reorder.Step;
    if (to < 0 || to >= (int)order.size())
      return;
    std::swap(order[index], order[to]);
  } else {
    order.erase(from);
    auto target = std::find(order.begin(), order.end(), s_Reorder.Target);
    if (target == order.end())
      return;
    order.insert(s_Reorder.After ? target + 1 : target, moving);
  }

  auto &osc = e.GetComponent<ObjectStateComponent>();
  // Keep keys for components the entity doesn't have right now out of the saved list.
  osc.ComponentOrder = order;
  osc.EditDirty = true;
  if (PrefabManager::TracksOverrides(e))
    osc.PrefabDirty = true;
  e.GetScene()->MarkDirty();
}

std::vector<const char *> GetComponentKeysInOrder(Entity selection) {
  CE_PROFILE_FUNCTION();
  std::vector<const char *> keys;
  for (const ComponentDrawer *d : OrderedDrawers(selection))
    keys.push_back(d->Key);
  return keys;
}

bool DrawComponentsHelper(Entity selection) {
  CE_PROFILE_FUNCTION();
  bool interacted = false;
  // Transform / RectTransform always lead, as in Unity, and can't be moved.
  if (selection.HasComponent<RectTransformComponent>())
    interacted |= DrawRectTransformComponent(selection);
  else
    interacted |= DrawTransformComponent(selection);

  const auto drawers = OrderedDrawers(selection);
  s_Reorder = {};
  for (size_t i = 0; i < drawers.size(); ++i) {
    s_DrawingComponentKey = drawers[i]->Key;
    s_DrawingCanMoveUp = i > 0;
    s_DrawingCanMoveDown = i + 1 < drawers.size();
    ImGui::PushID(drawers[i]->Key);
    interacted |= drawers[i]->Draw(selection);
    ImGui::PopID();
  }
  s_DrawingComponentKey = nullptr;

  // A drawer may have removed its component; re-check before reordering.
  if (!s_Reorder.Moving.empty()) {
    ApplyReorder(selection, OrderedDrawers(selection));
    interacted = true;
    s_Reorder = {};
  }
  return interacted;
}

bool DrawTransformComponent(Entity selection) {
  CE_PROFILE_FUNCTION();
  if (!selection.HasComponent<TransformComponent>())
    return false;

  auto &component = selection.GetComponent<TransformComponent>();
  bool edited = false;
  auto header = BeginComponent(selection, "Transform", component, edited, /*removable*/ false);

  if (header.Open) {
    ImGui::Spacing();

    if (ImGuiDraw::Vec3("Position", component.LocalPosition, 0.1f, 0.0f, 0.0f))
      edited = true;

    glm::vec3 rotation = glm::degrees(component.LocalRotation);
    if (ImGuiDraw::Vec3("Rotation", rotation, 0.1f, 0.0f, 0.0f)) {
      component.LocalRotation = glm::radians(rotation);
      edited = true;
    }

    if (ImGuiDraw::Vec3("Scale", component.LocalScale, 0.1f, 0.0f, 0.0f))
      edited = true;

    ImGui::TreePop();
  }

  return FinishComponent(selection, component, edited, header, "Transform");
}

bool DrawRectTransformComponent(Entity selection) {
  CE_PROFILE_FUNCTION();
  if (!selection.HasComponent<RectTransformComponent>())
    return false;

  const bool inCanvas = selection.GetScene()->IsUnderCanvas(selection);
  auto &component = selection.GetComponent<RectTransformComponent>();
  bool edited = false;
  auto header = BeginComponent(selection, "RectTransform", component, edited, !inCanvas);

  if (header.Open) {
    ImGui::Spacing();

    static std::vector<const char *> anchorOptions = {"Top Left", "Top Center", "Top Right", "Middle Left", "Center", "Middle Right", "Bottom Left", "Bottom Center", "Bottom Right", "Stretch All", "Custom"};
    int anchorSelection = (int)component.AnchorPreset;
    if (DrawEnumCombo("AnchorPreset", anchorSelection, anchorOptions)) {
      UIAnchorPreset preset = (UIAnchorPreset)anchorSelection;
      component.ApplyAnchorPreset(preset);
      // A stretched element fills its parent: clear the offsets.
      if (preset == UIAnchorPreset::StretchAll) {
        component.Size = {0.0f, 0.0f};
        component.Position = {0.0f, 0.0f};
      }
      edited = true;
    }

    bool anchorsEdited = false;
    if (ImGuiDraw::Vec2("Anchor Min", component.AnchorMin, 0.01f, 0.0f, 1.0f))
      anchorsEdited = true;
    if (ImGuiDraw::Vec2("Anchor Max", component.AnchorMax, 0.01f, 0.0f, 1.0f))
      anchorsEdited = true;
    if (anchorsEdited) {
      component.AnchorPreset = UIAnchorPreset::Custom;
      edited = true;
    }

    if (ImGuiDraw::Vec2("Pivot", component.Pivot, 0.01f, 0.0f, 1.0f))
      edited = true;

    const bool stretched = component.AnchorMin != component.AnchorMax;
    if (ImGuiDraw::Vec2("Position", component.Position, 0.5f, 0.0f, 0.0f))
      edited = true;
    if (ImGuiDraw::Vec2(stretched ? "Size Delta" : "Size", component.Size, 0.5f, 0.0f, 0.0f))
      edited = true;
    if (stretched)
      ImGui::TextDisabled("Size Delta is added to the stretched size (0 = fill).");

    if (ImGuiDraw::Vec1("Rotation", component.Rotation, 0.1f, 0.0f, 0.0f))
      edited = true;

    ImGui::Spacing();
    ImGui::TreePop();
  }

  return FinishComponent(selection, component, edited, header, "RectTransform");
}

bool DrawCanvasComponent(Entity selection) {
  CE_PROFILE_FUNCTION();
  if (!selection.HasComponent<CanvasComponent>())
    return false;

  auto &component = selection.GetComponent<CanvasComponent>();
  bool edited = false;
  auto header = BeginComponent(selection, "Canvas", component, edited);

  if (header.Open) {
    ImGui::Spacing();

    static std::vector<const char *> renderModes = {"Camera", "World Space"};
    int renderModeSelection = (int)component.RenderMode;
    if (DrawEnumCombo("Render Mode", renderModeSelection, renderModes)) {
      component.RenderMode = (CanvasRenderMode)renderModeSelection;
      edited = true;
    }

    if (ImGuiDraw::Int1("Sort Order", component.SortOrder))
      edited = true;

    Scene *scene = selection.GetScene();
    if (component.RenderMode == CanvasRenderMode::WorldSpace) {
      if (ImGuiDraw::Vec2("Size", component.WorldSize, 1.0f, 1.0f, 16384.0f))
        edited = true;
      if (ImGuiDraw::Vec1("Pixels Per Unit", component.PixelsPerUnit, 1.0f, 0.01f, 10000.0f))
        edited = true;
      ImGui::TextDisabled("Placed by this entity's Transform; seen by every camera.");
    } else {
      // Which camera it belongs to: drag one from the Hierarchy, or pick from the scene's cameras.
      Entity camera = component.RenderCamera ? scene->GetEntityByUUID(component.RenderCamera) : Entity{};
      const bool missing = component.RenderCamera != 0 && (!camera || !camera.HasComponent<CameraComponent>());
      std::string label = component.RenderCamera == 0 ? "Primary Camera"
                        : missing ? "Missing camera (using Primary)" : camera.GetName();
      ImGuiDraw::PropertyLabel("Render Camera");
      if (missing)
        ImGui::PushStyleColor(ImGuiCol_Text, EditorTheme::Warning);
      if (ImGui::BeginCombo("##RenderCamera", label.c_str())) {
        if (ImGui::Selectable("Primary Camera", component.RenderCamera == 0)) {
          component.RenderCamera = 0;
          edited = true;
        }
        for (auto id : scene->GetAllComponentsWith<CameraComponent>()) {
          Entity cam{id, scene};
          ImGui::PushID((void *)(uint64_t)cam.GetUUID());
          const bool primary = cam.GetComponent<CameraComponent>().Primary;
          const std::string name = cam.GetName() + (primary ? "  (primary)" : "");
          if (ImGui::Selectable(name.c_str(), component.RenderCamera == cam.GetUUID())) {
            component.RenderCamera = cam.GetUUID();
            edited = true;
          }
          ImGui::PopID();
        }
        ImGui::EndCombo();
      }
      if (missing)
        ImGui::PopStyleColor();
      if (ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload *p = ImGui::AcceptDragDropPayload("SCENE_HIERARCHY_ITEM")) {
          Entity dropped = scene->GetEntityByUUID(*static_cast<const UUID *>(p->Data));
          if (dropped && dropped.HasComponent<CameraComponent>()) {
            component.RenderCamera = dropped.GetUUID();
            edited = true;
          }
        }
        ImGui::EndDragDropTarget();
      }
      if (const UICanvasSpace *space = scene->GetCanvasSpace(selection.GetUUID()); space && !space->VisibleInGame)
        ImGui::TextDisabled("This camera isn't rendering: hidden in the game, dimmed here.");
    }

    if (component.RenderMode == CanvasRenderMode::Camera) {
    ImGui::Separator();

    static std::vector<const char *> scaleModes = {"Constant Pixel Size", "Scale With Screen Size"};
    int scaleModeSelection = (int)component.ScaleMode;
    if (DrawEnumCombo("UI Scale Mode", scaleModeSelection, scaleModes)) {
      component.ScaleMode = (CanvasScaleMode)scaleModeSelection;
      edited = true;
    }

    if (component.ScaleMode == CanvasScaleMode::ConstantPixelSize) {
      if (ImGuiDraw::Vec1("Scale Factor", component.ScaleFactor, 0.01f, 0.01f, 100.0f))
        edited = true;
    } else {
      if (ImGuiDraw::Vec2("Reference Resolution", component.ReferenceResolution, 1.0f, 1.0f, 16384.0f))
        edited = true;

      static std::vector<const char *> matchModes = {"Match Width Or Height", "Expand", "Shrink"};
      int matchModeSelection = (int)component.ScreenMatchMode;
      if (DrawEnumCombo("Screen Match Mode", matchModeSelection, matchModes)) {
        component.ScreenMatchMode  = (CanvasScreenMatchMode)matchModeSelection;
        edited = true;
      }

      if (component.ScreenMatchMode == CanvasScreenMatchMode::MatchWidthOrHeight) {
        if (ImGui::SliderFloat("Match", &component.MatchWidthOrHeight, 0.0f, 1.0f, "%.2f"))
          edited = true;
        ImGui::TextDisabled("0 = Width      1 = Height");
      }
    }
    } // Camera mode: screen scaling

    ImGui::Spacing();
    ImGui::TreePop();
  }

  return FinishComponent(selection, component, edited, header, "Canvas");
}

bool DrawCanvasGroupComponent(Entity selection) {
  CE_PROFILE_FUNCTION();
  if (!selection.HasComponent<CanvasGroupComponent>())
    return false;

  auto &component = selection.GetComponent<CanvasGroupComponent>();
  bool edited = false;
  auto header = BeginComponent(selection, "CanvasGroup", component, edited);

  if (header.Open) {
    ImGui::Spacing();

    if (ImGui::SliderFloat("Alpha", &component.Alpha, 0.0f, 1.0f, "%.2f"))
      edited = true;
    if (ImGuiDraw::CheckBox("Interactable", component.Interactable))
      edited = true;
    if (ImGuiDraw::CheckBox("Blocks Raycasts", component.BlocksRaycasts))
      edited = true;
    if (ImGuiDraw::CheckBox("Ignore Parent Groups", component.IgnoreParentGroups))
      edited = true;

    ImGui::Spacing();
    ImGui::TreePop();
  }

  return FinishComponent(selection, component, edited, header, "Canvas Group");
}

bool DrawGridLayoutComponent(Entity selection) {
  CE_PROFILE_FUNCTION();
  if (!selection.HasComponent<GridLayoutComponent>())
    return false;

  auto &component = selection.GetComponent<GridLayoutComponent>();
  bool edited = false;
  auto header = BeginComponent(selection, "GridLayout", component, edited);

  if (header.Open) {
    ImGui::Spacing();
    if (ImGuiDraw::Vec2("Cell Size", component.CellSize, 1.0f, 1.0f, 8192.0f)) {
      component.CellSize = glm::max(component.CellSize, glm::vec2(1.0f));
      edited = true;
    }
    if (ImGuiDraw::Vec2("Spacing", component.Spacing, 0.5f, 0.0f, 4096.0f)) {
      component.Spacing = glm::max(component.Spacing, glm::vec2(0.0f));
      edited = true;
    }
    if (ImGuiDraw::Vec4("Padding (L T R B)", component.Padding, 0.5f, 0.0f, 4096.0f)) {
      component.Padding = glm::max(component.Padding, glm::vec4(0.0f));
      edited = true;
    }
    static std::vector<const char *> constraints = {"Flexible", "Fixed Columns", "Fixed Rows"};
    int constraint = (int)component.Constraint;
    if (DrawEnumCombo("Constraint", constraint, constraints)) {
      component.Constraint = (GridConstraint)constraint;
      edited = true;
    }
    if (component.Constraint != GridConstraint::Flexible &&
        ImGuiDraw::Int1(component.Constraint == GridConstraint::FixedColumns ? "Columns" : "Rows", component.ConstraintCount, 1, 1, 1024)) {
      component.ConstraintCount = std::max(component.ConstraintCount, 1);
      edited = true;
    }
    static std::vector<const char *> axes = {"Horizontal", "Vertical"};
    int axis = (int)component.StartAxis;
    if (DrawEnumCombo("Fill Order", axis, axes)) {
      component.StartAxis = (GridStartAxis)axis;
      edited = true;
    }
    static std::vector<const char *> alignments = {"Left", "Center", "Right"};
    int alignment = (int)component.Alignment;
    if (DrawEnumCombo("Alignment", alignment, alignments)) {
      component.Alignment = (GridAlignment)alignment;
      edited = true;
    }

    ImGui::SeparatorText("Mask & Scrolling");
    if (ImGuiDraw::CheckBox("Mask", component.Mask))
      edited = true;
    if (ImGuiDraw::CheckBox("Scroll Vertical", component.ScrollVertical))
      edited = true;
    if (ImGuiDraw::CheckBox("Scroll Horizontal", component.ScrollHorizontal))
      edited = true;
    if (component.ScrollVertical || component.ScrollHorizontal) {
      if (ImGuiDraw::Vec1("Scroll Sensitivity", component.ScrollSensitivity, 0.5f, 0.0f, 1000.0f))
        edited = true;
      static std::vector<const char *> visibility = {"Hidden", "Auto", "Always"};
      if (component.ScrollVertical) {
        int v = (int)component.VerticalScrollbar;
        if (DrawEnumCombo("Vertical Scrollbar", v, visibility)) {
          component.VerticalScrollbar = (ScrollbarVisibility)v;
          edited = true;
        }
      }
      if (component.ScrollHorizontal) {
        int v = (int)component.HorizontalScrollbar;
        if (DrawEnumCombo("Horizontal Scrollbar", v, visibility)) {
          component.HorizontalScrollbar = (ScrollbarVisibility)v;
          edited = true;
        }
      }
      if (ImGuiDraw::Vec1("Scrollbar Width", component.ScrollbarWidth, 0.25f, 2.0f, 200.0f)) {
        component.ScrollbarWidth = std::max(component.ScrollbarWidth, 2.0f);
        edited = true;
      }
      if (ImGuiDraw::ColorEdit4("Scrollbar", component.ScrollbarColor))
        edited = true;
      if (ImGuiDraw::ColorEdit4("Scrollbar Track", component.ScrollbarTrackColor))
        edited = true;
    }
    if (component.ContentSize != glm::vec2(0.0f))
      ImGui::TextDisabled("Content %.0f x %.0f in %.0f x %.0f", component.ContentSize.x, component.ContentSize.y,
                          component.ViewSize.x, component.ViewSize.y);
    ImGui::Spacing();
    ImGui::TreePop();
  }

  return FinishComponent(selection, component, edited, header, "Grid Layout");
}

// An audio clip: a slot (click to pick, or drop one from the Assets panel) and a play button.
static bool DrawAudioClipSlot(const char *label, AssetHandle &clip) {
  auto am = Project::GetActive()->GetEditorAssetManager();
  bool changed = false;
  const bool valid = clip != 0 && am->GetAssetType(clip) == AssetType::AudioClip;
  const std::string name = valid ? am->GetMetaData(clip).AssetName : (clip != 0 ? "Missing" : "None");
  ImGui::PushID(label);
  ImGuiDraw::PropertyLabel(label);
  const float button = ImGui::GetFrameHeight();
  const float fieldW = glm::max<float>(80.0f, ImGui::GetContentRegionAvail().x - (valid ? button + 4.0f : 0.0f));
  ImGui::PushStyleColor(ImGuiCol_Button, EditorTheme::Field);
  ImGui::PushStyleColor(ImGuiCol_ButtonHovered, EditorTheme::FieldHovered);
  ImGui::PushStyleColor(ImGuiCol_ButtonActive, EditorTheme::FieldActive);
  if (ImGui::Button((name + "##Slot").c_str(), ImVec2(fieldW, 0.0f)))
    ImGui::OpenPopup("ClipPicker");
  ImGui::PopStyleColor(3);
  if (ImGui::BeginDragDropTarget()) {
    if (const ImGuiPayload *p = ImGui::AcceptDragDropPayload("ASSET_BROWSER_ITEM")) {
      uint64_t parsed = 0;
      const char *raw = static_cast<const char *>(p->Data);
      std::from_chars(raw, raw + std::strlen(raw), parsed);
      if (am->GetAssetType(parsed) == AssetType::AudioClip) {
        clip = parsed;
        changed = true;
      }
    }
    ImGui::EndDragDropTarget();
  }
  if (valid) {
    ImGui::SameLine(0.0f, 4.0f);
    const auto path = std::filesystem::absolute(Project::GetAssetDirectory() / am->GetMetaData(clip).SourceFilePath);
    const bool playing = AudioEngine::IsPreviewing(path);
    if (ImGui::Button(playing ? "||" : ">", ImVec2(button, 0.0f)))
      playing ? AudioEngine::StopPreview() : AudioEngine::PlayPreview(path);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip(playing ? "Stop" : "Listen");
  }
  if (ImGui::BeginPopup("ClipPicker")) {
    if (ImGui::Selectable("None", clip == 0)) {
      clip = 0;
      changed = true;
    }
    std::vector<std::pair<std::string, AssetHandle>> clips;
    for (const auto &[h, md] : am->GetAssetRegistry())
      if (md.Type == AssetType::AudioClip)
        clips.push_back({md.AssetName, h});
    std::sort(clips.begin(), clips.end());
    for (const auto &[n, h] : clips) {
      ImGui::PushID((void *)(uint64_t)h);
      if (ImGui::Selectable(n.c_str(), clip == h)) {
        clip = h;
        changed = true;
      }
      ImGui::PopID();
    }
    if (clips.empty())
      ImGui::TextDisabled("No audio in the project: drop a .wav, .mp3 or .flac in.");
    ImGui::EndPopup();
  }
  ImGui::PopID();
  return changed;
}

bool DrawAudioSourceComponent(Entity selection) {
  CE_PROFILE_FUNCTION();
  if (!selection.HasComponent<AudioSourceComponent>())
    return false;
  auto &component = selection.GetComponent<AudioSourceComponent>();
  bool edited = false;
  auto header = BeginComponent(selection, "AudioSource", component, edited);
  if (header.Open) {
    ImGui::Spacing();
    edited |= DrawAudioClipSlot("Clip", component.Clip);
    // The bus: one of the project's mixer buses.
    std::vector<std::string> buses;
    for (const AudioBus &b : Project::GetConfig().Audio.Buses)
      buses.push_back(b.Name);
    if (std::find(buses.begin(), buses.end(), component.Bus) == buses.end())
      buses.push_back(component.Bus); // (one that was removed still shows, and plays to Master)
    if (ImGuiDraw::Combo("Output Bus", component.Bus, buses))
      edited = true;
    edited |= ImGuiDraw::Vec1("Volume", component.Volume, 0.01f, 0.0f, 4.0f);
    edited |= ImGuiDraw::Vec1("Pitch", component.Pitch, 0.01f, 0.01f, 8.0f);
    edited |= ImGuiDraw::CheckBox("Loop", component.Loop);
    edited |= ImGuiDraw::CheckBox("Play On Start", component.PlayOnStart);
    edited |= ImGuiDraw::CheckBox("Spatial (3D)", component.Spatial);
    if (component.Spatial) {
      edited |= ImGuiDraw::Vec1("Min Distance", component.MinDistance, 0.1f, 0.01f, 10000.0f);
      edited |= ImGuiDraw::Vec1("Max Distance", component.MaxDistance, 0.1f, 0.01f, 10000.0f);
      component.MaxDistance = std::max(component.MaxDistance, component.MinDistance);
    }
    component.Volume = std::max(component.Volume, 0.0f);
    component.Pitch = std::clamp(component.Pitch, 0.01f, 8.0f);
    ImGui::Spacing();
    ImGui::TreePop();
  }
  return FinishComponent(selection, component, edited, header, "Audio Source");
}

bool DrawAudioListenerComponent(Entity selection) {
  CE_PROFILE_FUNCTION();
  if (!selection.HasComponent<AudioListenerComponent>())
    return false;
  auto &component = selection.GetComponent<AudioListenerComponent>();
  bool edited = false;
  auto header = BeginComponent(selection, "AudioListener", component, edited);
  if (header.Open) {
    ImGui::Spacing();
    edited |= ImGuiDraw::CheckBox("Active", component.Active);
    ImGui::TextDisabled("The game hears from here (without one: the primary camera).");
    ImGui::Spacing();
    ImGui::TreePop();
  }
  return FinishComponent(selection, component, edited, header, "Audio Listener");
}

bool DrawNetworkObjectComponent(Entity selection) {
  CE_PROFILE_FUNCTION();
  if (!selection.HasComponent<NetworkObjectComponent>())
    return false;
  auto &component = selection.GetComponent<NetworkObjectComponent>();
  bool edited = false;
  auto header = BeginComponent(selection, "NetworkObject", component, edited);
  if (header.Open) {
    ImGui::Spacing();
    edited |= ImGuiDraw::CheckBox("Sync Transform", component.SyncTransform);
    if (component.SyncTransform) {
      edited |= ImGuiDraw::CheckBox("Sync Scale", component.SyncScale);
      int authority = (int)component.Authority;
      if (DrawEnumCombo("Authority", authority, {"Server", "Owner", "Predicted"})) {
        component.Authority = (NetworkAuthority)authority;
        edited = true;
      }
      edited |= ImGuiDraw::CheckBox("Interpolate", component.Interpolate);
      if (component.Authority == NetworkAuthority::Owner)
        edited |= ImGuiDraw::CheckBox("Transferable", component.Transferable); // (players pick it up)
    }
    ImGui::TextDisabled(component.Authority == NetworkAuthority::Owner ? "The client that owns it moves it; the server passes it on."
                        : component.Authority == NetworkAuthority::Predicted
                            ? "The server moves it from its owner's input; the owner predicts."
                            : "The server moves it; clients show it.");
    ImGui::Spacing();
    ImGui::TreePop();
  }
  return FinishComponent(selection, component, edited, header, "Network Object");
}

bool DrawAvatarComponent(Entity selection) {
  CE_PROFILE_FUNCTION();
  if (!selection.HasComponent<AvatarComponent>())
    return false;
  auto &component = selection.GetComponent<AvatarComponent>();
  bool edited = false;
  auto header = BeginComponent(selection, "Avatar", component, edited);
  if (header.Open) {
    ImGui::Spacing();
    ImGui::TextDisabled("Posed from its tracking (Avatar.SetTracking) while playing.");
    if (ImGui::TreeNodeEx("Bones", ImGuiTreeNodeFlags_SpanAvailWidth)) {
      ImGui::TextDisabled("Children by name (empty: the name shown). Hips, Chest and Head are needed.");
      for (size_t i = 0; i < (size_t)AvatarBone::Count; ++i) {
        std::string &name = component.Bones[i];
        std::string shown = component.BoneName((AvatarBone)i);
        if (ImGuiDraw::TextEdit(AvatarBoneName((AvatarBone)i), shown)) {
          name = shown == AvatarBoneName((AvatarBone)i) ? std::string() : shown;
          edited = true;
        }
      }
      edited |= ImGuiDraw::TextEdit("Finger Prefix", component.FingerPrefix);
      ImGui::TreePop();
    }
    edited |= ImGuiDraw::Vec1("Step Distance", component.StepDistance, 0.01f, 0.01f, 5.0f);
    edited |= ImGuiDraw::Vec1("Step Duration", component.StepDuration, 0.01f, 0.02f, 5.0f);
    edited |= ImGuiDraw::Vec1("Step Height", component.StepHeight, 0.01f, 0.0f, 2.0f);
    edited |= ImGuiDraw::Vec1("Body Turn Angle", component.BodyTurnAngle, 1.0f, 0.0f, 180.0f);
    edited |= ImGuiDraw::Vec1("Max Finger Curl", component.MaxFingerCurl, 1.0f, 0.0f, 180.0f);
    edited |= ImGuiDraw::Vec3("Palm Direction", component.PalmDirection, 0.05f);
    edited |= ImGuiDraw::Vec3("Elbow Direction", component.ElbowDirection, 0.05f);
    ImGui::TextDisabled("Directions are the right hand's, as made (facing -Z); the left mirrors them.");
    ImGui::Spacing();
    ImGui::TreePop();
  }
  return FinishComponent(selection, component, edited, header, "Avatar");
}

bool DrawXRRigComponent(Entity selection) {
  CE_PROFILE_FUNCTION();
  if (!selection.HasComponent<XRRigComponent>())
    return false;
  auto &component = selection.GetComponent<XRRigComponent>();
  bool edited = false;
  auto header = BeginComponent(selection, "XR Rig", component, edited);
  if (header.Open) {
    ImGui::Spacing();
    ImGui::TextDisabled("Moves its Head camera and Left / Right Hand children with the headset (Settings > XR).");
    edited |= ImGuiDraw::Vec1("Resolution Scale", component.ResolutionScale, 0.05f, 0.25f, 2.0f);
    edited |= ImGuiDraw::Vec1("Near Clip", component.NearClip, 0.005f, 0.001f, 10.0f);
    edited |= ImGuiDraw::Vec1("Far Clip", component.FarClip, 1.0f, 1.0f, 100000.0f);
    edited |= ImGuiDraw::CheckBox("Standing Space", component.StandingSpace);
    edited |= ImGuiDraw::CheckBox("Hand Tracking", component.HandTracking);
    edited |= ImGuiDraw::CheckBox("Show Hand Joints", component.ShowHandJoints);
    edited |= ImGuiDraw::CheckBox("Hand Models With Controllers", component.HandModelsWithControllers);
    {
      int v = (int)component.Simulator;
      if (ImGuiDraw::Combo("Simulator", v, {"Off", "When No Headset", "Always"})) {
        component.Simulator = (XRSimulatorMode)v;
        edited = true;
      }
    }
    edited |= ImGuiDraw::Vec1("Simulated Height", component.SimulatedHeight, 0.01f, 0.3f, 2.5f);
    edited |= ImGuiDraw::CheckBox("Passthrough", component.Passthrough);
    edited |= ImGuiDraw::CheckBox("Chroma Key Passthrough", component.ChromaKeyPassthrough);
    edited |= ImGuiDraw::ColorEdit3("Chroma Key Color", component.ChromaKeyColor);
    edited |= ImGuiDraw::CheckBox("Physical Hands", component.PhysicalHands);
    if (component.PhysicalHands) {
      edited |= ImGuiDraw::Vec1("Arm Length", component.ArmLength, 0.01f, 0.1f, 2.0f);
      edited |= ImGuiDraw::Vec1("Hand Radius", component.HandRadius, 0.001f, 0.005f, 0.2f);
      ImGuiDraw::PropertyLabel("Hand Layers", "The interaction layers the hands stop at (Project Settings > Layers)");
      edited |= ImGuiDraw::LayerMask("##HandLayers", component.HandLayers, Project::GetConfig().Layers.Interaction.data(), LayerSettings::kCount);
    }
    ImGui::Spacing();
    ImGui::TreePop();
  }
  return FinishComponent(selection, component, edited, header, "XR Rig");
}

bool DrawXRGrabbableComponent(Entity selection) {
  CE_PROFILE_FUNCTION();
  if (!selection.HasComponent<XRGrabbableComponent>())
    return false;
  auto &component = selection.GetComponent<XRGrabbableComponent>();
  bool edited = false;
  auto header = BeginComponent(selection, "XR Grabbable", component, edited);
  if (header.Open) {
    ImGui::Spacing();
    ImGui::TextDisabled("Picked up with a hand's grip (or a fist); thrown with a Rigidbody 3D.");
    edited |= ImGuiDraw::Vec1("Grab Radius", component.GrabRadius, 0.01f, 0.01f, 2.0f);
    edited |= ImGuiDraw::CheckBox("Keep Offset", component.KeepOffset);
    edited |= ImGuiDraw::Vec1("Throw Multiplier", component.ThrowMultiplier, 0.05f, 0.0f, 10.0f);
    edited |= ImGuiDraw::CheckBox("Haptics", component.Haptics);
    edited |= ImGuiDraw::CheckBox("Physical", component.Physical);
    if (component.Physical) {
      ImGui::TextDisabled("Pushed after the hand: it collides while held (needs a Rigidbody 3D).");
      edited |= ImGuiDraw::Vec1("Break Distance", component.BreakDistance, 0.01f, 0.05f, 5.0f);
    }
    ImGui::Spacing();
    ImGui::TreePop();
  }
  return FinishComponent(selection, component, edited, header, "XR Grabbable");
}

bool DrawXRGrabAnchorComponent(Entity selection) {
  CE_PROFILE_FUNCTION();
  if (!selection.HasComponent<XRGrabAnchorComponent>())
    return false;
  auto &component = selection.GetComponent<XRGrabAnchorComponent>();
  bool edited = false;
  auto header = BeginComponent(selection, "XR Grab Anchor", component, edited);
  if (header.Open) {
    ImGui::Spacing();
    ImGui::TextDisabled("Where a hand takes hold of the XR Grabbable this is on (or under): snapped");
    ImGui::TextDisabled("to the grip, -Z through the fist. A Length makes it a handle along Z.");
    {
      int v = (int)component.Strength;
      if (ImGuiDraw::Combo("Strength", v, {"Strong", "Moderate", "Weak"})) {
        component.Strength = (XRGripStrength)v;
        edited = true;
      }
    }
    edited |= ImGuiDraw::Vec1("Length", component.Length, 0.01f, 0.0f, 5.0f);
    edited |= ImGuiDraw::Vec1("Radius", component.Radius, 0.005f, 0.01f, 1.0f);
    {
      int v = component.Hand + 1;
      if (ImGuiDraw::Combo("Hand", v, {"Either", "Left", "Right"})) {
        component.Hand = v - 1;
        edited = true;
      }
    }
    ImGui::Spacing();
    ImGui::TreePop();
  }
  return FinishComponent(selection, component, edited, header, "XR Grab Anchor");
}

bool DrawXRLocomotionComponent(Entity selection) {
  CE_PROFILE_FUNCTION();
  if (!selection.HasComponent<XRLocomotionComponent>())
    return false;
  auto &component = selection.GetComponent<XRLocomotionComponent>();
  bool edited = false;
  auto header = BeginComponent(selection, "XR Locomotion", component, edited);
  if (header.Open) {
    ImGui::Spacing();
    ImGui::TextDisabled("Moves the rig: walk with one stick, turn or teleport with the other.");
    edited |= ImGuiDraw::CheckBox("Walk", component.Walk);
    edited |= ImGuiDraw::Vec1("Move Speed", component.MoveSpeed, 0.05f, 0.0f, 20.0f);
    {
      int v = component.MoveHand + 0;
      if (ImGuiDraw::Combo("Move Hand", v, {"Left", "Right"})) {
        component.MoveHand = v - 0;
        edited = true;
      }
    }
    {
      int v = (int)component.TurnMode;
      if (ImGuiDraw::Combo("Turn Mode", v, {"Snap", "Smooth", "Off"})) {
        component.TurnMode = (XRTurnMode)v;
        edited = true;
      }
    }
    edited |= ImGuiDraw::Vec1("Snap Angle", component.SnapAngle, 1.0f, 1.0f, 180.0f);
    edited |= ImGuiDraw::Vec1("Turn Speed", component.TurnSpeed, 1.0f, 1.0f, 720.0f);
    edited |= ImGuiDraw::CheckBox("Teleport", component.Teleport);
    edited |= ImGuiDraw::Vec1("Teleport Reach", component.TeleportReach, 0.1f, 1.0f, 50.0f);
    edited |= ImGuiDraw::Vec1("Max Ground Slope", component.MaxGroundSlope, 1.0f, 0.0f, 89.0f);
    edited |= ImGuiDraw::CheckBox("Follow Ground", component.FollowGround);
    if (component.FollowGround)
      edited |= ImGuiDraw::Vec1("Step Height", component.StepHeight, 0.01f, 0.0f, 2.0f);
    ImGui::Spacing();
    ImGui::TreePop();
  }
  return FinishComponent(selection, component, edited, header, "XR Locomotion");
}

bool DrawXRUIPointerComponent(Entity selection) {
  CE_PROFILE_FUNCTION();
  if (!selection.HasComponent<XRUIPointerComponent>())
    return false;
  auto &component = selection.GetComponent<XRUIPointerComponent>();
  bool edited = false;
  auto header = BeginComponent(selection, "XR UI Pointer", component, edited);
  if (header.Open) {
    ImGui::Spacing();
    ImGui::TextDisabled("Lasers and fingertips on world-space UI (needs an Event System).");
    {
      int v = component.Hand + 0;
      if (ImGuiDraw::Combo("Hand", v, {"Left", "Right", "Either"})) {
        component.Hand = v - 0;
        edited = true;
      }
    }
    edited |= ImGuiDraw::Vec1("Max Distance", component.MaxDistance, 0.1f, 0.1f, 100.0f);
    edited |= ImGuiDraw::Vec1("Idle Length", component.IdleLength, 0.01f, 0.0f, 5.0f);
    edited |= ImGuiDraw::CheckBox("Show Laser", component.ShowLaser);
    edited |= ImGuiDraw::CheckBox("Haptics", component.Haptics);
    edited |= ImGuiDraw::CheckBox("Touch", component.Touch);
    edited |= ImGuiDraw::Vec1("Touch Hover", component.TouchHover, 0.001f, 0.0f, 0.5f);
    edited |= ImGuiDraw::Vec1("Touch Press", component.TouchPress, 0.001f, -0.05f, 0.1f);
    edited |= ImGuiDraw::Vec1("Touch Release", component.TouchRelease, 0.001f, -0.05f, 0.2f);
    ImGui::Spacing();
    ImGui::TreePop();
  }
  return FinishComponent(selection, component, edited, header, "XR UI Pointer");
}

bool DrawXRHandModelComponent(Entity selection) {
  CE_PROFILE_FUNCTION();
  if (!selection.HasComponent<XRHandModelComponent>())
    return false;
  auto &component = selection.GetComponent<XRHandModelComponent>();
  bool edited = false;
  auto header = BeginComponent(selection, "XR Hand Model", component, edited);
  if (header.Open) {
    ImGui::Spacing();
    ImGui::TextDisabled("Drawn from the hand's joints while it shows as a hand.");
    {
      int v = component.Hand + 1;
      if (ImGuiDraw::Combo("Hand", v, {"From Name", "Left", "Right"})) {
        component.Hand = v - 1;
        edited = true;
      }
    }
    edited |= ImGuiDraw::ColorEdit4("Color", component.Color);
    edited |= ImGuiDraw::Vec1("Thickness", component.Thickness, 0.001f, 0.002f, 0.1f);
    edited |= ImGuiDraw::Vec1("Palm Thickness", component.PalmThickness, 0.001f, 0.002f, 0.1f);
    ImGui::Spacing();
    ImGui::TreePop();
  }
  return FinishComponent(selection, component, edited, header, "XR Hand Model");
}

bool DrawXRAvatarComponent(Entity selection) {
  CE_PROFILE_FUNCTION();
  if (!selection.HasComponent<XRAvatarComponent>())
    return false;
  auto &component = selection.GetComponent<XRAvatarComponent>();
  bool edited = false;
  auto header = BeginComponent(selection, "XR Avatar", component, edited);
  if (header.Open) {
    ImGui::Spacing();
    ImGui::TextDisabled("Puts the player in the Avatar on this object (their own copy only).");
    {
      int v = component.OwnHeadRenderLayer;
      if (ImGuiDraw::Int1("Own Head Render Layer", v, 1, 1, 31)) {
        component.OwnHeadRenderLayer = v;
        edited = true;
      }
    }
    edited |= ImGuiDraw::CheckBox("Hide Rig Hands", component.HideRigHands);
    edited |= ImGuiDraw::Vec3("Head Offset", component.HeadOffset, 0.01f);
    edited |= ImGuiDraw::Vec3("Hand Offset", component.HandOffset, 0.01f);
    edited |= ImGuiDraw::Vec3("Hand Rotation", component.HandRotation, 1.0f);
    ImGui::Spacing();
    ImGui::TreePop();
  }
  return FinishComponent(selection, component, edited, header, "XR Avatar");
}

bool DrawAnimatorComponent(Entity selection) {
  CE_PROFILE_FUNCTION();
  if (!selection.HasComponent<AnimatorComponent>())
    return false;
  auto &component = selection.GetComponent<AnimatorComponent>();
  bool edited = false;
  auto header = BeginComponent(selection, "Animator", component, edited);
  if (header.Open) {
    ImGui::Spacing();
    auto am = Project::GetActive()->GetEditorAssetManager();
    const AssetHandle h = component.Controller;
    const bool valid = h != 0 && am->GetAssetType(h) == AssetType::AnimatorController;
    ImGuiDraw::PropertyLabel("Controller");
    const float openW = valid ? ImGui::CalcTextSize("Open").x + ImGui::GetStyle().FramePadding.x * 2.0f + 4.0f : 0.0f;
    ImGui::PushStyleColor(ImGuiCol_Button, EditorTheme::Field);
    if (ImGui::Button(((valid ? am->GetMetaData(h).AssetName : (h ? "Missing" : "None")) + "##Controller").c_str(),
                      ImVec2(std::max(80.0f, ImGui::GetContentRegionAvail().x - openW), 0.0f)))
      ImGui::OpenPopup("ControllerPicker");
    ImGui::PopStyleColor();
    if (ImGui::BeginDragDropTarget()) {
      if (const ImGuiPayload *p = ImGui::AcceptDragDropPayload("ASSET_BROWSER_ITEM")) {
        uint64_t parsed = 0;
        const char *raw = static_cast<const char *>(p->Data);
        std::from_chars(raw, raw + std::strlen(raw), parsed);
        if (am->GetAssetType(parsed) == AssetType::AnimatorController) {
          component.Controller = parsed;
          edited = true;
        }
      }
      ImGui::EndDragDropTarget();
    }
    if (valid) {
      ImGui::SameLine(0.0f, 4.0f);
      if (ImGui::Button("Open"))
        AnimatorPanel::Open(h);
    }
    if (ImGui::BeginPopup("ControllerPicker")) {
      if (ImGui::Selectable("None", h == 0)) {
        component.Controller = 0;
        edited = true;
      }
      for (const auto &[handle, md] : am->GetAssetRegistry())
        if (md.Type == AssetType::AnimatorController && ImGui::Selectable((md.AssetName + "##" + std::to_string(handle)).c_str(), handle == h)) {
          component.Controller = handle;
          edited = true;
        }
      ImGui::EndPopup();
    }
    edited |= ImGuiDraw::Vec1("Speed", component.Speed, 0.01f, 0.0f, 10.0f);
    if (selection.GetScene()->IsRunning())
      if (const AnimatorPlayback *p = selection.GetScene()->GetAnimatorPlayback(selection); p && valid)
        if (auto c = AssetManager::GetAsset<AnimatorController>(h); c && p->State >= 0 && p->State < (int)c->States.size())
          ImGui::TextDisabled("Playing: %s%s", c->States[p->State].Name.c_str(),
                              p->Next >= 0 && p->Next < (int)c->States.size() ? (" -> " + c->States[p->Next].Name).c_str() : "");
    ImGui::Spacing();
    ImGui::TreePop();
  }
  return FinishComponent(selection, component, edited, header, "Animator");
}

bool DrawPanelComponent(Entity selection) {
  CE_PROFILE_FUNCTION();
  if (!selection.HasComponent<PanelComponent>())
    return false;

  auto &component = selection.GetComponent<PanelComponent>();
  bool edited = false;
  auto header = BeginComponent(selection, "Panel", component, edited);

  if (header.Open) {
    ImGui::Spacing();

    if (DrawTextureSlot("Image", component.Texture, component.Atlas, component.AtlasRegion))
      edited = true;
    if (ImGuiDraw::ColorEdit4("Color", component.Color))
      edited = true;
    if (ImGuiDraw::CheckBox("Raycast Target", component.RaycastTarget))
      edited = true;

    ImGui::Spacing();
    ImGui::TreePop();
  }

  return FinishComponent(selection, component, edited, header, "Panel");
}

// Font slot: click to pick from engine and project fonts, drop a font asset on it, or clear it
// back to the default (0).
static bool DrawFontSlot(const char *label, AssetHandle &font) {
  CE_PROFILE_FUNCTION();
  auto am = Project::GetActive()->GetEditorAssetManager();
  bool changed = false;

  auto fontName = [&](AssetHandle h) {
    const auto &md = am->GetMetaData(h);
    return am->IsEngineAsset(h) ? md.AssetName + " (Engine)" : md.AssetName;
  };

  const bool valid = font != 0 && am->GetAssetType(font) == AssetType::Font;
  std::string name;
  if (valid)
    name = fontName(font);
  else if (font != 0)
    name = "Missing (using Default)";
  else if (AssetHandle def = am->GetDefaultFont())
    name = "Default (" + am->GetMetaData(def).AssetName + ")";
  else
    name = "Default (none found)";

  ImGui::PushID(label);
  ImGui::BeginGroup();
  ImGuiDraw::PropertyLabel(label);

  const bool hasValue = font != 0;
  const float clearW = hasValue ? (ImGui::GetFrameHeight() + 4.0f) : 0.0f;
  const float fieldW = glm::max<float>(80.0f, ImGui::GetContentRegionAvail().x - clearW);

  ImGui::PushStyleColor(ImGuiCol_Button, EditorTheme::Field);
  ImGui::PushStyleColor(ImGuiCol_ButtonHovered, EditorTheme::FieldHovered);
  ImGui::PushStyleColor(ImGuiCol_ButtonActive, EditorTheme::FieldActive);
  if (ImGui::Button((name + "##Slot").c_str(), ImVec2(fieldW, 0.0f)))
    ImGui::OpenPopup("FontPicker");
  ImGui::PopStyleColor(3);

  if (ImGui::BeginDragDropTarget()) {
    if (const ImGuiPayload *p = ImGui::AcceptDragDropPayload("ASSET_BROWSER_ITEM")) {
      const char *raw = static_cast<const char *>(p->Data);
      size_t len = static_cast<size_t>(p->DataSize);
      if (len > 0 && raw[len - 1] == '\0')
        --len;
      std::string_view sv(raw, len);
      uint64_t parsed = 0;
      auto [ptr, ec] = std::from_chars(sv.data(), sv.data() + sv.size(), parsed);
      if (ec == std::errc() && ptr == sv.data() + sv.size()) {
        if (am->GetAssetType(parsed) == AssetType::Font) {
          font = parsed;
          changed = true;
        } else {
          CE_API_WARN("Cannot use {0} as a font", AssetTypeToString(am->GetAssetType(parsed)));
        }
      }
    }
    ImGui::EndDragDropTarget();
  }

  if (ImGui::BeginPopup("FontPicker")) {
    if (ImGui::Selectable("Default", font == 0)) {
      font = 0;
      changed = true;
    }

    const std::vector<AssetHandle> engineFonts = am->GetEngineFonts();
    if (!engineFonts.empty()) {
      ImGui::SeparatorText("Engine");
      for (AssetHandle h : engineFonts) {
        ImGui::PushID((void *)(uint64_t)h);
        if (ImGui::Selectable(am->GetMetaData(h).AssetName.c_str(), font == h)) {
          font = h;
          changed = true;
        }
        ImGui::PopID();
      }
    }

    std::vector<AssetHandle> projectFonts;
    for (const auto &[h, md] : am->GetAssetRegistry())
      if (md.Type == AssetType::Font)
        projectFonts.push_back(h);
    std::sort(projectFonts.begin(), projectFonts.end(), [&](AssetHandle a, AssetHandle b) {
      return am->GetMetaData(a).AssetName < am->GetMetaData(b).AssetName;
    });
    if (!projectFonts.empty()) {
      ImGui::SeparatorText("Project");
      for (AssetHandle h : projectFonts) {
        ImGui::PushID((void *)(uint64_t)h);
        if (ImGui::Selectable(am->GetMetaData(h).AssetName.c_str(), font == h)) {
          font = h;
          changed = true;
        }
        ImGui::PopID();
      }
    }
    ImGui::EndPopup();
  }

  if (hasValue) {
    ImGui::SameLine(0.0f, 4.0f);
    if (ImGui::Button("x##Clear", ImVec2(ImGui::GetFrameHeight(), 0.0f))) {
      font = 0;
      changed = true;
    }
  }

  ImGui::EndGroup();
  ImGui::PopID();
  return changed;
}

bool DrawTextComponent(Entity selection) {
  CE_PROFILE_FUNCTION();
  if (!selection.HasComponent<TextComponent>())
    return false;

  auto &component = selection.GetComponent<TextComponent>();
  bool edited = false;
  auto header = BeginComponent(selection, "Text", component, edited);

  if (header.Open) {
    ImGui::Spacing();

    if (ImGuiDraw::MultiLineTextEdit("Text", component.Text, ImGui::GetTextLineHeight() * 4.0f))
      edited = true;
    if (DrawFontSlot("Font", component.Font))
      edited = true;
    if (ImGuiDraw::CheckBox("Auto Size", component.AutoSize))
      edited = true;
    if (component.AutoSize) {
      // The size actually used is whatever fits the rect; these bound it.
      if (ImGuiDraw::Vec1("Min Size", component.MinFontSize, 0.5f, 1.0f, 512.0f)) {
        component.MinFontSize = std::max(component.MinFontSize, 1.0f);
        component.MaxFontSize = std::max(component.MaxFontSize, component.MinFontSize);
        edited = true;
      }
      if (ImGuiDraw::Vec1("Max Size", component.MaxFontSize, 0.5f, 1.0f, 512.0f)) {
        component.MaxFontSize = std::max(component.MaxFontSize, 1.0f);
        component.MinFontSize = std::min(component.MinFontSize, component.MaxFontSize);
        edited = true;
      }
    } else if (ImGuiDraw::Vec1("Font Size", component.FontSize, 0.5f, 1.0f, 512.0f)) {
      component.FontSize = std::max(component.FontSize, 1.0f);
      edited = true;
    }
    if (ImGuiDraw::ColorEdit4("Color", component.Color))
      edited = true;

    ImGui::Spacing();
    static std::vector<const char *> horizontal = {"Left", "Center", "Right"};
    static std::vector<const char *> vertical = {"Top", "Middle", "Bottom"};
    int h = (int)component.Alignment;
    if (DrawEnumCombo("Alignment", h, horizontal)) {
      component.Alignment = (TextAlignment)h;
      edited = true;
    }
    int v = (int)component.VerticalAlignment;
    if (DrawEnumCombo("Vertical Align", v, vertical)) {
      component.VerticalAlignment = (TextVerticalAlignment)v;
      edited = true;
    }
    if (ImGuiDraw::CheckBox("Wrap", component.Wrap))
      edited = true;
    if (ImGuiDraw::Vec1("Line Spacing", component.LineSpacing, 0.01f, 0.1f, 5.0f))
      edited = true;
    if (ImGuiDraw::Vec1("Char Spacing", component.CharacterSpacing, 0.1f, -50.0f, 100.0f))
      edited = true;
    if (ImGuiDraw::CheckBox("Raycast Target", component.RaycastTarget))
      edited = true;

    ImGui::Spacing();
    ImGui::TreePop();
  }

  return FinishComponent(selection, component, edited, header, "Text");
}

// A reference to a descendant by its name path (see Scene::FindDescendantByPath). Picks from a
// list of the entity's descendants; shows when the path no longer resolves.
static bool DrawChildPathField(const char *label, Entity owner, std::string &path) {
  CE_PROFILE_FUNCTION();
  Scene *scene = owner.GetScene();
  bool changed = false;

  std::vector<std::string> paths;
  std::function<void(Entity, const std::string &)> collect = [&](Entity e, const std::string &prefix) {
    for (UUID id : e.GetComponent<RelationshipComponent>().Children) {
      Entity child = scene->GetEntityByUUID(id);
      if (!child)
        continue;
      const std::string p = prefix.empty() ? child.GetName() : prefix + "/" + child.GetName();
      paths.push_back(p);
      collect(child, p);
    }
  };
  collect(owner, "");

  const bool resolves = path.empty() || scene->FindDescendantByPath(owner, path);
  std::string shown = path.empty() ? "None" : path;
  if (!resolves)
    shown += " (missing)";

  ImGui::PushID(label);
  ImGuiDraw::PropertyLabel(label);
  ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
  if (!resolves)
    ImGui::PushStyleColor(ImGuiCol_Text, EditorTheme::Warning);
  const bool open = ImGui::BeginCombo("##Path", shown.c_str());
  if (!resolves)
    ImGui::PopStyleColor();
  if (open) {
    if (ImGui::Selectable("None", path.empty())) {
      path.clear();
      changed = true;
    }
    for (const std::string &p : paths) {
      if (ImGui::Selectable(p.c_str(), p == path)) {
        path = p;
        changed = true;
      }
    }
    ImGui::EndCombo();
  }
  ImGui::PopID();
  return changed;
}

bool DrawSliderComponent(Entity selection) {
  CE_PROFILE_FUNCTION();
  if (!selection.HasComponent<SliderComponent>())
    return false;

  auto &component = selection.GetComponent<SliderComponent>();
  bool edited = false;
  auto header = BeginComponent(selection, "Slider", component, edited);

  if (header.Open) {
    ImGui::Spacing();

    if (ImGuiDraw::Vec1("Min Value", component.MinValue, 0.1f))
      edited = true;
    if (ImGuiDraw::Vec1("Max Value", component.MaxValue, 0.1f))
      edited = true;
    if (ImGuiDraw::CheckBox("Whole Numbers", component.WholeNumbers))
      edited = true;

    // The value is edited as a slider over its own range.
    float value = component.Value;
    ImGuiDraw::PropertyLabel("Value");
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
    const float lo = std::min(component.MinValue, component.MaxValue);
    const float hi = std::max(component.MinValue, component.MaxValue);
    if (lo < hi && ImGui::SliderFloat("##Value", &value, lo, hi, component.WholeNumbers ? "%.0f" : "%.3f")) {
      component.Value = component.Sanitize(value);
      edited = true;
    }

    static std::vector<const char *> directions = {"Left To Right", "Right To Left", "Bottom To Top", "Top To Bottom"};
    int dir = (int)component.Direction;
    if (DrawEnumCombo("Direction", dir, directions)) {
      component.Direction = (UISliderDirection)dir;
      edited = true;
    }

    ImGui::Spacing();
    if (DrawChildPathField("Fill", selection, component.FillPath))
      edited = true;
    if (DrawChildPathField("Handle", selection, component.HandlePath))
      edited = true;
    ImGui::TextDisabled("Fill and Handle anchors are driven by the value.");

    ImGui::Spacing();
    ImGui::TreePop();
  }

  return FinishComponent(selection, component, edited, header, "Slider");
}

static bool DrawUIEventList(Entity owner, const char *name, UIEventList &list, UIArgType valueType,
                            const char *valueName); // (below, with the Button's)

bool DrawInputTextComponent(Entity selection) {
  CE_PROFILE_FUNCTION();
  if (!selection.HasComponent<InputTextComponent>())
    return false;

  auto &component = selection.GetComponent<InputTextComponent>();
  bool edited = false;
  auto header = BeginComponent(selection, "Input Text", component, edited);

  if (header.Open) {
    ImGui::Spacing();

    if (ImGuiDraw::TextEdit("Text", component.Text))
      edited = true;
    if (ImGuiDraw::TextEdit("Placeholder", component.Placeholder))
      edited = true;
    static std::vector<const char *> updates = {"On Edit", "On Return"};
    int update = (int)component.UpdateOn;
    if (DrawEnumCombo("Update On", update, updates)) {
      component.UpdateOn = (UIInputTextUpdate)update;
      edited = true;
    }
    ImGui::TextDisabled(component.UpdateOn == UIInputTextUpdate::OnEdit ? "OnValueChanged runs as it's typed."
                                                                        : "OnValueChanged runs when Return is pressed.");
    if (ImGuiDraw::Int1("Character Limit", component.CharacterLimit, 1, 0, 100000))
      edited = true;
    if (ImGuiDraw::CheckBox("Select All On Focus", component.SelectAllOnFocus))
      edited = true;
    if (ImGuiDraw::CheckBox("Password", component.Password))
      edited = true;

    if (ImGui::TreeNodeEx("Style", ImGuiTreeNodeFlags_SpanAvailWidth)) {
      if (DrawFontSlot("Font", component.Font)) edited = true;
      if (ImGuiDraw::Vec1("Font Size", component.FontSize, 0.5f, 1.0f, 512.0f)) edited = true;
      static std::vector<const char *> horizontal = {"Left", "Center", "Right"};
      int h = (int)component.Alignment;
      if (DrawEnumCombo("Alignment", h, horizontal)) {
        component.Alignment = (TextAlignment)h;
        edited = true;
      }
      if (ImGuiDraw::Vec2("Padding", component.Padding, 0.5f, 0.0f, 512.0f)) edited = true;
      if (ImGuiDraw::ColorEdit4("Text", component.TextColor)) edited = true;
      if (ImGuiDraw::ColorEdit4("Placeholder", component.PlaceholderColor)) edited = true;
      if (ImGuiDraw::ColorEdit4("Caret", component.CaretColor)) edited = true;
      if (ImGuiDraw::ColorEdit4("Selection", component.SelectionColor)) edited = true;
      ImGui::TreePop();
    }

    ImGui::Spacing();
    ImGui::SeparatorText("Events");
    for (size_t i = 0; i < component.Events.size(); ++i)
      if (DrawUIEventList(selection, UIInputTextEventName((UIInputTextEvent)i), component.Events[i], UIArgType::String,
                          "text"))
        edited = true;

    ImGui::Spacing();
    ImGui::TreePop();
  }

  return FinishComponent(selection, component, edited, header, "Input Text");
}

bool DrawDropdownComponent(Entity selection) {
  CE_PROFILE_FUNCTION();
  if (!selection.HasComponent<DropdownComponent>())
    return false;

  auto &component = selection.GetComponent<DropdownComponent>();
  bool edited = false;
  auto header = BeginComponent(selection, "Dropdown", component, edited);

  if (header.Open) {
    ImGui::Spacing();

    // Current value, as a combo of the options themselves.
    ImGuiDraw::PropertyLabel("Value");
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
    const char *current = component.HasValidValue() ? component.Options[component.Value].c_str() : "None";
    if (ImGui::BeginCombo("##Value", current)) {
      for (int i = 0; i < (int)component.Options.size(); ++i) {
        ImGui::PushID(i);
        if (ImGui::Selectable(component.Options[i].c_str(), i == component.Value)) {
          component.Value = i;
          edited = true;
        }
        ImGui::PopID();
      }
      ImGui::EndCombo();
    }

    if (DrawChildPathField("Caption", selection, component.CaptionPath))
      edited = true;

    // Options: rename in place, reorder, add, remove.
    if (ImGui::TreeNodeEx("Options", ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_SpanAvailWidth)) {
      int removeAt = -1, moveUp = -1;
      for (int i = 0; i < (int)component.Options.size(); ++i) {
        ImGui::PushID(i);
        const float buttons = ImGui::GetFrameHeight() * 2.0f + ImGui::GetStyle().ItemSpacing.x * 2.0f;
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - buttons);
        char buf[256];
        std::snprintf(buf, sizeof(buf), "%s", component.Options[i].c_str());
        if (ImGui::InputText("##Option", buf, sizeof(buf))) {
          component.Options[i] = buf;
          edited = true;
        }
        ImGui::SameLine();
        ImGui::BeginDisabled(i == 0);
        if (ImGui::ArrowButton("##Up", ImGuiDir_Up))
          moveUp = i;
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::Button("x", ImVec2(ImGui::GetFrameHeight(), 0.0f)))
          removeAt = i;
        ImGui::PopID();
      }
      if (moveUp > 0) {
        std::swap(component.Options[moveUp], component.Options[moveUp - 1]);
        if (component.Value == moveUp) component.Value--;
        else if (component.Value == moveUp - 1) component.Value++;
        edited = true;
      }
      if (removeAt >= 0) {
        component.Options.erase(component.Options.begin() + removeAt);
        if (component.Value > removeAt || component.Value >= (int)component.Options.size())
          component.Value = std::max(0, component.Value - 1);
        edited = true;
      }
      if (ImGui::Button("Add Option", ImVec2(-1.0f, 0.0f))) {
        component.Options.push_back("Option " + std::to_string(component.Options.size() + 1));
        edited = true;
      }
      ImGui::TreePop();
    }

    if (ImGui::TreeNodeEx("List Style", ImGuiTreeNodeFlags_SpanAvailWidth)) {
      if (DrawFontSlot("Font", component.Font)) edited = true;
      if (ImGuiDraw::Vec1("Font Size", component.FontSize, 0.5f, 1.0f, 256.0f)) edited = true;
      if (ImGuiDraw::Vec1("Item Height", component.ItemHeight, 0.5f, 4.0f, 512.0f)) edited = true;
      if (ImGuiDraw::Vec1("Text Padding", component.TextPadding, 0.5f, 0.0f, 256.0f)) edited = true;
      if (ImGuiDraw::ColorEdit4("List", component.ListColor)) edited = true;
      if (ImGuiDraw::ColorEdit4("Highlight", component.ItemHighlightColor)) edited = true;
      if (ImGuiDraw::ColorEdit4("Selected", component.ItemSelectedColor)) edited = true;
      if (ImGuiDraw::ColorEdit4("Text", component.TextColor)) edited = true;
      ImGui::TreePop();
    }

    ImGui::Spacing();
    ImGui::TreePop();
  }

  return FinishComponent(selection, component, edited, header, "Dropdown");
}

// ---- Editor-configured events (Unity's UnityEvent list) ----

static const char *ArgTypeName(UIArgType t) {
  CE_PROFILE_FUNCTION();
  switch (t) {
    case UIArgType::Bool: return "bool";
    case UIArgType::Int: return "int";
    case UIArgType::Float: return "float";
    case UIArgType::String: return "string";
    case UIArgType::Vec2: return "vec2";
    case UIArgType::Vec3: return "vec3";
    case UIArgType::Color: return "color";
    default: return "";
  }
}

// The entity slot: shows the target, takes an entity dragged from the hierarchy, and opens a
// searchable list of the scene's entities. 0 = the entity that owns the event ("Self").
static bool DrawEventTargetSlot(Entity owner, UUID &target) {
  CE_PROFILE_FUNCTION();
  Scene *scene = owner.GetScene();
  bool changed = false;
  Entity resolved = target == 0 ? owner : scene->GetEntityByUUID(target);

  std::string label = target == 0 ? "Self (" + owner.GetName() + ")"
                                  : (resolved ? resolved.GetName() : std::string("Missing entity"));
  if (!resolved)
    ImGui::PushStyleColor(ImGuiCol_Text, EditorTheme::Warning);
  if (ImGui::Button((label + "##Target").c_str(), ImVec2(ImGui::GetContentRegionAvail().x, 0.0f)))
    ImGui::OpenPopup("EventTargetPicker");
  if (!resolved)
    ImGui::PopStyleColor();
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Drag an entity from the Hierarchy here, or click to pick one");

  if (ImGui::BeginDragDropTarget()) {
    if (const ImGuiPayload *p = ImGui::AcceptDragDropPayload("SCENE_HIERARCHY_ITEM")) {
      const UUID dropped = *static_cast<const UUID *>(p->Data);
      target = dropped == owner.GetUUID() ? UUID(0) : dropped;
      changed = true;
    }
    ImGui::EndDragDropTarget();
  }

  if (ImGui::BeginPopup("EventTargetPicker")) {
    static char filter[64] = "";
    if (ImGui::IsWindowAppearing()) {
      filter[0] = '\0';
      ImGui::SetKeyboardFocusHere();
    }
    ImGui::InputTextWithHint("##Filter", "Search", filter, sizeof(filter));
    if (ImGui::Selectable("Self", target == 0)) {
      target = 0;
      changed = true;
    }
    ImGui::Separator();
    ImGui::BeginChild("##Entities", ImVec2(260.0f, 240.0f));
    std::vector<std::pair<std::string, UUID>> entities;
    for (auto id : scene->GetAllComponentsWith<NameComponent>()) {
      Entity e{id, scene};
      entities.emplace_back(e.GetName(), e.GetUUID());
    }
    std::sort(entities.begin(), entities.end());
    std::string needle = filter;
    std::transform(needle.begin(), needle.end(), needle.begin(), ::tolower);
    for (const auto &[name, id] : entities) {
      std::string lower = name;
      std::transform(lower.begin(), lower.end(), lower.begin(), ::tolower);
      if (!needle.empty() && lower.find(needle) == std::string::npos)
        continue;
      ImGui::PushID((void *)(uint64_t)id);
      if (ImGui::Selectable(name.c_str(), id == target)) {
        target = id == owner.GetUUID() ? UUID(0) : id;
        changed = true;
        ImGui::CloseCurrentPopup();
      }
      ImGui::PopID();
    }
    ImGui::EndChild();
    ImGui::EndPopup();
  }
  return changed;
}

// The function picker: properties of the target's components, then its scripts' methods.
static bool DrawEventMemberPicker(Entity target, UIPersistentCall &call) {
  CE_PROFILE_FUNCTION();
  bool changed = false;
  std::string label = UIEvents::DescribeMember(call);

  // Flag a call that no longer matches its target, so it isn't silently skipped at runtime.
  bool valid = true;
  if (!call.Member.empty() && target) {
    if (call.Kind == UICallKind::SetProperty) {
      const UIProperty *p = UIEvents::FindProperty(call.Member);
      valid = p && p->Has(target);
    } else if (const size_t dot = call.Member.find('.'); dot != std::string::npos) {
      valid = false;
      const std::string cls = call.Member.substr(0, dot), method = call.Member.substr(dot + 1);
      for (const auto &m : ScriptEngine::GetMutable().GetUICallableMethods(cls))
        if (m.Name == method && m.Argument == call.Argument.Type)
          valid = true;
      if (valid && (!target.HasComponent<ScriptComponentContainer>() ||
                    std::none_of(target.GetComponent<ScriptComponentContainer>().Scripts.begin(),
                                 target.GetComponent<ScriptComponentContainer>().Scripts.end(),
                                 [&](const ScriptComponent &sc) { return sc.ClassName == cls; })))
        valid = false;
    }
  }
  if (!valid)
    label += "  (not on target)";

  ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
  if (!valid)
    ImGui::PushStyleColor(ImGuiCol_Text, EditorTheme::Warning);
  const bool open = ImGui::BeginCombo("##Member", label.c_str(), ImGuiComboFlags_HeightLarge);
  if (!valid)
    ImGui::PopStyleColor();
  if (!open)
    return false;

  if (ImGui::Selectable("No Function", call.Member.empty())) {
    call.Member.clear();
    call.Argument = {};
    changed = true;
  }

  if (target) {
    // Properties, grouped by component, only for components the target has.
    const char *group = nullptr;
    bool groupOpen = false;
    for (const UIProperty &p : UIEvents::Properties()) {
      if (!p.Has(target))
        continue;
      if (!group || std::strcmp(group, p.Component) != 0) {
        if (groupOpen)
          ImGui::TreePop();
        group = p.Component;
        groupOpen = ImGui::TreeNodeEx(group, ImGuiTreeNodeFlags_SpanAvailWidth);
      }
      if (!groupOpen)
        continue;
      const std::string text = std::string(p.Name) + "  (" + ArgTypeName(p.Type) + ")";
      if (ImGui::Selectable(text.c_str(), call.Kind == UICallKind::SetProperty && call.Member == p.Id)) {
        call.Kind = UICallKind::SetProperty;
        call.Member = p.Id;
        p.Get(target, call.Argument); // start from the target's current value
        changed = true;
      }
    }
    if (groupOpen)
      ImGui::TreePop();

    // Script methods, per script on the target.
    if (target.HasComponent<ScriptComponentContainer>()) {
      for (const ScriptComponent &sc : target.GetComponent<ScriptComponentContainer>().Scripts) {
        const auto methods = ScriptEngine::GetMutable().GetUICallableMethods(sc.ClassName);
        const std::string header = sc.ClassName + " (script)";
        if (!ImGui::TreeNodeEx(header.c_str(), ImGuiTreeNodeFlags_SpanAvailWidth))
          continue;
        if (methods.empty())
          ImGui::TextDisabled("No public methods taking (), bool, int, float or const std::string&");
        for (const UICallableMethod &m : methods) {
          const std::string member = sc.ClassName + "." + m.Name;
          if (ImGui::Selectable(m.Signature.c_str(), call.Kind == UICallKind::CallScript && call.Member == member)) {
            call.Kind = UICallKind::CallScript;
            call.Member = member;
            if (call.Argument.Type != m.Argument) {
              call.Argument = {};
              call.Argument.Type = m.Argument;
            }
            changed = true;
          }
        }
        ImGui::TreePop();
      }
    }
  }
  ImGui::EndCombo();
  return changed;
}

static bool DrawEventArgument(UIArgument &a) {
  CE_PROFILE_FUNCTION();
  ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
  switch (a.Type) {
    case UIArgType::Bool:   return ImGui::Checkbox("##Arg", &a.Bool);
    case UIArgType::Int:    return ImGui::DragInt("##Arg", &a.Int);
    case UIArgType::Float:  return ImGui::DragFloat("##Arg", &a.Float, 0.01f);
    case UIArgType::Vec2:   return ImGui::DragFloat2("##Arg", &a.Vec.x, 0.1f);
    case UIArgType::Vec3:   return ImGui::DragFloat3("##Arg", &a.Vec.x, 0.1f);
    case UIArgType::Color:  return ImGui::ColorEdit4("##Arg", &a.Vec.x);
    case UIArgType::String: {
      char buf[512];
      std::snprintf(buf, sizeof(buf), "%s", a.String.c_str());
      if (ImGui::InputText("##Arg", buf, sizeof(buf))) {
        a.String = buf;
        return true;
      }
      return false;
    }
    default: return false;
  }
}

// One event: a collapsible list of calls, each "[x] target | function | argument".
// `valueType`/`valueName`: the event carries a value of its own (an Input Text's text) that a
// call taking that type can be given instead of a fixed argument.
static bool DrawUIEventList(Entity owner, const char *name, UIEventList &list,
                            UIArgType valueType, const char *valueName) {
  CE_PROFILE_FUNCTION();
  bool changed = false;
  ImGui::PushID(name);

  const std::string header = std::string(name) + (list.Empty() ? "" : "  (" + std::to_string(list.Calls.size()) + ")");
  ImGui::PushStyleColor(ImGuiCol_Header, EditorTheme::SubHeader);
  const bool open = ImGui::CollapsingHeader((header + "###" + name).c_str());
  ImGui::PopStyleColor();

  if (open) {
    int removeAt = -1;
    for (int i = 0; i < (int)list.Calls.size(); ++i) {
      UIPersistentCall &call = list.Calls[i];
      ImGui::PushID(i);
      ImGui::BeginGroup();

      if (ImGui::Checkbox("##Enabled", &call.Enabled))
        changed = true;
      ImGui::SameLine();
      // Target, function and argument stacked in a column left of the remove button.
      const float removeW = ImGui::GetFrameHeight();
      const float w = ImGui::GetContentRegionAvail().x - removeW - ImGui::GetStyle().ItemSpacing.x;
      ImGui::BeginChild("##Row", ImVec2(w, 0.0f), ImGuiChildFlags_AutoResizeY);
      if (DrawEventTargetSlot(owner, call.Target))
        changed = true;
      Entity target = UIEvents::ResolveTarget(owner, call);
      if (DrawEventMemberPicker(target, call))
        changed = true;
      const bool canTakeValue = valueType != UIArgType::None && call.Argument.Type == valueType && !call.Member.empty();
      if (canTakeValue) {
        const std::string label = std::string("Pass the ") + (valueName ? valueName : "value");
        if (ImGui::Checkbox(label.c_str(), &call.Dynamic))
          changed = true;
      }
      if (call.Argument.Type != UIArgType::None && !call.Member.empty() && !(canTakeValue && call.Dynamic) &&
          DrawEventArgument(call.Argument))
        changed = true;
      ImGui::EndChild();
      ImGui::SameLine();
      if (ImGui::Button("x", ImVec2(removeW, 0.0f)))
        removeAt = i;

      ImGui::EndGroup();
      ImGui::Separator();
      ImGui::PopID();
    }
    if (removeAt >= 0) {
      list.Calls.erase(list.Calls.begin() + removeAt);
      changed = true;
    }
    if (ImGui::Button("+ Add Call", ImVec2(-1.0f, 0.0f))) {
      list.Calls.push_back({}); // targets Self until changed
      changed = true;
    }
  }

  ImGui::PopID();
  return changed;
}

bool DrawButtonComponent(Entity selection) {
  CE_PROFILE_FUNCTION();
  if (!selection.HasComponent<ButtonVisualComponent>())
    return false;

  auto &component = selection.GetComponent<ButtonVisualComponent>();
  bool edited = false;
  auto header = BeginComponent(selection, "Button", component, edited);

  if (header.Open) {
    ImGui::Spacing();

    if (DrawTextureSlot("Image", component.Texture, component.Atlas, component.AtlasRegion))
      edited = true;
    if (ImGuiDraw::ColorEdit4("Normal Color", component.NormalColor))
      edited = true;
    if (ImGuiDraw::CheckBox("Raycast Target", component.RaycastTarget))
      edited = true;

    ImGui::Spacing();
    ImGui::SeparatorText("Events");
    for (size_t i = 0; i < component.Events.size(); ++i)
      if (DrawUIEventList(selection, UIButtonEventName((UIButtonEvent)i), component.Events[i], UIArgType::None, nullptr))
        edited = true;

    ImGui::Spacing();
    ImGui::TreePop();
  }

  return FinishComponent(selection, component, edited, header, "Button");
}

bool DrawSelectableComponent(Entity selection) {
  CE_PROFILE_FUNCTION();
  if (!selection.HasComponent<SelectableComponent>())
    return false;

  auto &component = selection.GetComponent<SelectableComponent>();
  bool edited = false;
  auto header = BeginComponent(selection, "Selectable", component, edited);

  if (header.Open) {
    ImGui::Spacing();

    if (ImGuiDraw::CheckBox("Interactable", component.Interactable))
      edited = true;
    if (ImGuiDraw::CheckBox("Navigable", component.Navigable))
      edited = true;

    static std::vector<const char *> transitions = {"None", "Color Tint"};
    int transitionSelection = (int)component.Transition;
    if (DrawEnumCombo("Transition", transitionSelection, transitions)) {
      component.Transition = (UITransition)transitionSelection;
      edited = true;
    }

    if (component.Transition == UITransition::ColorTint) {
      if (ImGui::TreeNodeEx("Colors", ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_SpanAvailWidth)) {
        if (ImGuiDraw::ColorEdit4("Normal", component.NormalTint)) edited = true;
        if (ImGuiDraw::ColorEdit4("Highlighted", component.HighlightedTint)) edited = true;
        if (ImGuiDraw::ColorEdit4("Pressed", component.PressedTint)) edited = true;
        if (ImGuiDraw::ColorEdit4("Selected", component.SelectedTint)) edited = true;
        if (ImGuiDraw::ColorEdit4("Disabled", component.DisabledTint)) edited = true;
        ImGui::TreePop();
      }
      if (ImGuiDraw::Vec1("Fade Duration", component.FadeDuration, 0.01f, 0.0f, 10.0f))
        edited = true;
      if (ImGuiDraw::CheckBox("Tint Children", component.TintChildren))
        edited = true;
    }

    ImGui::Spacing();
    ImGui::TreePop();
  }

  return FinishComponent(selection, component, edited, header, "Selectable");
}

bool DrawEventListenerComponent(Entity selection) {
  CE_PROFILE_FUNCTION();
  if (!selection.HasComponent<EventSystemComponent>())
    return false;

  auto &component = selection.GetComponent<EventSystemComponent>();
  bool edited = false;
  auto header = BeginComponent(selection, "EventSystem", component, edited);

  if (header.Open) {
    ImGui::Spacing();

    if (ImGuiDraw::CheckBox("Pointer Input", component.PointerInput)) edited = true;
    if (ImGuiDraw::CheckBox("Navigation Input", component.NavigationInput)) edited = true;
    if (ImGuiDraw::CheckBox("Deselect On Empty Click", component.DeselectOnEmptyClick)) edited = true;
    if (ImGuiDraw::Vec1("Drag Threshold", component.DragThreshold, 0.5f, 0.0f, 200.0f)) edited = true;
    if (ImGuiDraw::Vec1("Double Click Time", component.DoubleClickTime, 0.01f, 0.05f, 2.0f)) edited = true;

    // First Selected: drop a hierarchy entity that has a Selectable.
    Entity first = selection.GetScene()->GetEntityByUUID(component.FirstSelected);
    ImGuiDraw::DataField("First Selected", first ? first.GetName() : "(none)");
    if (ImGui::BeginDragDropTarget()) {
      if (const ImGuiPayload *p = ImGui::AcceptDragDropPayload("SCENE_HIERARCHY_ITEM")) {
        UUID dropped = *(UUID *)p->Data;
        Entity d = selection.GetScene()->GetEntityByUUID(dropped);
        if (d && d.HasComponent<SelectableComponent>()) {
          component.FirstSelected = dropped;
          edited = true;
        }
      }
      ImGui::EndDragDropTarget();
    }
    if (component.FirstSelected != 0) {
      ImGui::SameLine();
      if (ImGui::SmallButton("x##ClearFirst")) { component.FirstSelected = 0; edited = true; }
    }

    // Only the first active EventSystem runs.
    int count = 0;
    for (auto id : selection.GetScene()->GetAllComponentsWith<EventSystemComponent>()) { (void)id; ++count; }
    if (count > 1)
      ImGui::TextColored(EditorTheme::Warning,
                         "Multiple EventSystems: only the first active one is used.");

    ImGui::Spacing();
    ImGui::TreePop();
  }

  return FinishComponent(selection, component, edited, header, "Event System");
}

// A Shader asset slot: drop a shader from the Assets panel, or pick one from the list. Double-
// clicking it opens the Shader Editor. 0 = the built-in sprite shader.
static bool DrawShaderSlot(const char *label, AssetHandle &shader) {
  CE_PROFILE_FUNCTION();
  auto am = Project::GetActive()->GetEditorAssetManager();
  bool changed = false;
  const bool valid = shader != 0 && am->IsAssetHandleValid(shader) && am->GetAssetType(shader) == AssetType::Shader;
  std::string name = shader == 0 ? "Default (built-in)" : valid ? am->GetMetaData(shader).AssetName : "Missing";

  ImGui::PushID(label);
  ImGuiDraw::PropertyLabel(label, "A custom sprite shader, made in the Shader Editor");
  const float clearW = shader ? ImGui::GetFrameHeight() + 4.0f : 0.0f;
  ImGui::PushStyleColor(ImGuiCol_Button, EditorTheme::Field);
  ImGui::PushStyleColor(ImGuiCol_ButtonHovered, EditorTheme::FieldHovered);
  ImGui::PushStyleColor(ImGuiCol_ButtonActive, EditorTheme::FieldActive);
  if (ImGui::Button((name + "##ShaderSlot").c_str(), ImVec2(std::max(80.0f, ImGui::GetContentRegionAvail().x - clearW), 0.0f)))
    ImGui::OpenPopup("##PickShader");
  ImGui::PopStyleColor(3);
  const bool editable = EditorExtensions::CanOpenAsset(AssetType::Shader);
  if (editable && valid && ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
    EditorExtensions::OpenAsset(shader);
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
    ImGui::SetTooltip(editable ? "Click to pick, drop a shader here, double-click to edit it"
                               : "Click to pick, or drop a shader here");

  if (ImGui::BeginDragDropTarget()) {
    if (const ImGuiPayload *p = ImGui::AcceptDragDropPayload("ASSET_BROWSER_ITEM")) {
      const char *raw = static_cast<const char *>(p->Data);
      size_t len = (size_t)p->DataSize;
      if (len > 0 && raw[len - 1] == '\0')
        --len;
      uint64_t parsed = 0;
      if (std::from_chars(raw, raw + len, parsed).ec == std::errc() && am->IsAssetHandleValid(parsed) &&
          am->GetAssetType(parsed) == AssetType::Shader) {
        shader = parsed;
        changed = true;
      }
    }
    ImGui::EndDragDropTarget();
  }

  if (ImGui::BeginPopup("##PickShader")) {
    if (ImGui::Selectable("Default (built-in)", shader == 0)) {
      shader = 0;
      changed = true;
    }
    std::vector<std::pair<std::string, AssetHandle>> shaders;
    for (const auto &[handle, meta] : am->GetAssetRegistry())
      if (meta.Type == AssetType::Shader)
        shaders.emplace_back(meta.AssetName, handle);
    std::sort(shaders.begin(), shaders.end());
    for (const auto &[shaderName, handle] : shaders) {
      ImGui::PushID((int)(uint64_t)handle);
      if (ImGui::Selectable(shaderName.c_str(), shader == handle)) {
        shader = handle;
        changed = true;
      }
      ImGui::PopID();
    }
    if (shaders.empty())
      ImGui::TextDisabled("No shaders yet: Assets panel > right-click > Create Shader");
    ImGui::EndPopup();
  }

  if (shader) {
    ImGui::SameLine(0.0f, 4.0f);
    if (ImGuiDraw::CloseButton("##ClearShader")) {
      shader = 0;
      changed = true;
    }
  }
  ImGui::PopID();
  return changed;
}

bool DrawSpriteRendererComponent(Entity selection) {
  CE_PROFILE_FUNCTION();
  if (!selection.HasComponent<SpriteRendererComponent>())
    return false;

  auto &component = selection.GetComponent<SpriteRendererComponent>();
  bool edited = false;
  auto header = BeginComponent(selection, "SpriteRenderer", component, edited);

  if (header.Open) {
    ImGui::Spacing();

    if (DrawTextureSlot("Sprite", component.Texture, component.Atlas, component.AtlasRegion))
      edited = true;
    if (ImGuiDraw::ColorEdit4("Color", component.Color))
      edited = true;
    if (ImGuiDraw::Vec1("Tiling Factor", component.TilingFactor, 0.1f, 0.0f, 100.0f))
      edited = true;
    if (DrawShaderSlot("Shader", component.Shader))
      edited = true;

    ImGui::Spacing();
    ImGui::TreePop();
  }

  return FinishComponent(selection, component, edited, header, "Sprite Renderer");
}

// An asset field: a button showing the asset's name that opens a list to pick from (the
// `builtins` first, then the project's assets of `type`), takes a drop from the Assets panel,
// and clears with the x beside it.
bool DrawAssetSlot(const char *label, const char *tooltip, AssetHandle &handle, AssetType type,
                          const std::vector<std::pair<std::string, AssetHandle>> &builtins, const char *noneLabel) {
  CE_PROFILE_FUNCTION();
  auto am = Project::GetActive()->GetEditorAssetManager();
  bool changed = false;
  std::string name = noneLabel;
  if (handle) {
    name = "Missing";
    for (const auto &[builtinName, builtin] : builtins)
      if (builtin == handle)
        name = builtinName;
    if (am->IsAssetHandleValid(handle) && am->GetAssetType(handle) == type)
      name = am->GetMetaData(handle).AssetName;
  }

  ImGui::PushID(label);
  ImGuiDraw::PropertyLabel(label, tooltip);
  const float clearW = handle ? ImGui::GetFrameHeight() + 4.0f : 0.0f;
  ImGui::PushStyleColor(ImGuiCol_Button, EditorTheme::Field);
  ImGui::PushStyleColor(ImGuiCol_ButtonHovered, EditorTheme::FieldHovered);
  ImGui::PushStyleColor(ImGuiCol_ButtonActive, EditorTheme::FieldActive);
  if (ImGui::Button((name + "##Slot").c_str(), ImVec2(std::max(80.0f, ImGui::GetContentRegionAvail().x - clearW), 0.0f)))
    ImGui::OpenPopup("##Pick");
  ImGui::PopStyleColor(3);
  const bool openable = handle && EditorExtensions::CanOpenAsset(type);
  if (openable && ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
    EditorExtensions::OpenAsset(handle, type); // (built-in meshes too)
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
    ImGui::SetTooltip(openable ? "Click to pick, drop one from the Assets panel, double-click to edit it"
                               : "Click to pick, or drop one from the Assets panel");

  if (ImGui::BeginDragDropTarget()) {
    if (const ImGuiPayload *p = ImGui::AcceptDragDropPayload("ASSET_BROWSER_ITEM")) {
      const char *raw = static_cast<const char *>(p->Data);
      size_t len = (size_t)p->DataSize;
      if (len > 0 && raw[len - 1] == '\0')
        --len;
      uint64_t parsed = 0;
      if (std::from_chars(raw, raw + len, parsed).ec == std::errc() && am->IsAssetHandleValid(parsed) &&
          am->GetAssetType(parsed) == type) {
        handle = parsed;
        changed = true;
      }
    }
    ImGui::EndDragDropTarget();
  }
  if (handle) {
    ImGui::SameLine(0.0f, 4.0f);
    if (ImGui::Button("x", ImVec2(ImGui::GetFrameHeight(), 0.0f))) {
      handle = 0;
      changed = true;
    }
  }

  if (ImGui::BeginPopup("##Pick")) {
    if (ImGui::Selectable(noneLabel, handle == 0)) {
      handle = 0;
      changed = true;
    }
    for (const auto &[builtinName, builtin] : builtins)
      if (ImGui::Selectable(builtinName.c_str(), handle == builtin)) {
        handle = builtin;
        changed = true;
      }
    std::vector<std::pair<std::string, AssetHandle>> assets;
    for (const auto &[h, meta] : am->GetAssetRegistry())
      if (meta.Type == type)
        assets.emplace_back(meta.AssetName, h);
    std::sort(assets.begin(), assets.end());
    if (!assets.empty())
      ImGui::Separator();
    for (const auto &[assetName, h] : assets) {
      ImGui::PushID((int)(uint64_t)h);
      if (ImGui::Selectable(assetName.c_str(), handle == h)) {
        handle = h;
        changed = true;
      }
      ImGui::PopID();
    }
    ImGui::EndPopup();
  }
  ImGui::PopID();
  return changed;
}

bool DrawMeshRendererComponent(Entity selection) {
  CE_PROFILE_FUNCTION();
  if (!selection.HasComponent<MeshRendererComponent>())
    return false;
  auto &component = selection.GetComponent<MeshRendererComponent>();
  bool edited = false;
  auto header = BeginComponent(selection, "MeshRenderer", component, edited);
  if (header.Open) {
    ImGui::Spacing();
    std::vector<std::pair<std::string, AssetHandle>> primitives;
    for (int p = 1; p < (int)MeshPrimitive::Count; ++p)
      primitives.emplace_back(MeshLibrary::GetPrimitiveName((MeshPrimitive)p),
                              MeshLibrary::GetPrimitiveHandle((MeshPrimitive)p));
    edited |= DrawAssetSlot("Mesh", "A built-in shape, or a model imported into the project (.glb, .gltf, .obj, .blend)",
                            component.Mesh, AssetType::Mesh, primitives, "None");
    Ref<Mesh> mesh = MeshLibrary::Get(component.Mesh);
    if (mesh) {
      ImGuiDraw::PropertyLabel("");
      ImGui::TextDisabled("%u triangles, %zu submesh%s", mesh->GetTriangleCount(), mesh->GetSubMeshes().size(),
                          mesh->GetSubMeshes().size() == 1 ? "" : "es");
      // A material slot per submesh, named after it ("Element N" if it has no name).
      const auto &submeshes = mesh->GetSubMeshes();
      if (component.Materials.size() < submeshes.size())
        component.Materials.resize(submeshes.size(), AssetHandle(0)); // (not an edit: empty slots)
      ImGui::Spacing();
      ImGui::SeparatorText("Materials");
      for (size_t i = 0; i < submeshes.size(); ++i) {
        const MeshMaterial &own = mesh->GetMaterials()[submeshes[i].MaterialIndex];
        std::string label = submeshes.size() == 1 ? std::string("Material")
                            : !submeshes[i].Name.empty() ? submeshes[i].Name
                                                         : "Element " + std::to_string(i);
        label += "##Material" + std::to_string(i);
        const std::string none = own.Name.empty() || own.Name == "Default" ? "Default" : own.Name + " (imported)";
        edited |= DrawAssetSlot(label.c_str(), "A material (Assets > Create Material); empty: the mesh's own",
                                component.Materials[i], AssetType::Material, {}, none.c_str());
      }
    }
    ImGui::Spacing();
    edited |= ImGuiDraw::CheckBox("Cast Shadows", component.CastShadows);
    int lod = (int)component.Lod;
    if (ImGuiDraw::Int1("Level of Detail", lod, 1, 0, (int)Mesh::kMaxLods - 1)) {
      component.Lod = (uint32_t)std::clamp(lod, 0, (int)Mesh::kMaxLods - 1);
      edited = true;
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
      ImGui::SetTooltip("0: the mesh itself; each level after has about half the triangles (games set it by distance)");
    if (mesh && component.Lod > 0) {
      const uint32_t levels = mesh->GetLodCount();
      ImGuiDraw::PropertyLabel("");
      if (levels > component.Lod)
        ImGui::TextDisabled("%u triangles at this level",
                            [&] {
                              uint32_t triangles = 0;
                              for (uint32_t i = 0; i < (uint32_t)mesh->GetSubMeshes().size(); ++i)
                                if (const Ref<VertexArray> &array = mesh->GetVertexArray(i, component.Lod);
                                    array && array->GetIndexBuffer())
                                  triangles += array->GetIndexBuffer()->GetCount() / 3;
                              return triangles;
                            }());
      else
        ImGui::TextDisabled("%u level%s so far: the most detailed is drawn", levels, levels == 1 ? "" : "s");
    }
    ImGui::TreePop();
  }
  return FinishComponent(selection, component, edited, header, "Mesh Renderer");
}

bool DrawDirectionalLightComponent(Entity selection) {
  CE_PROFILE_FUNCTION();
  if (!selection.HasComponent<DirectionalLightComponent>())
    return false;
  auto &component = selection.GetComponent<DirectionalLightComponent>();
  bool edited = false;
  auto header = BeginComponent(selection, "DirectionalLight", component, edited);
  if (header.Open) {
    ImGui::Spacing();
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextDisabled("Shines along the object's forward (-Z) direction: rotate it to aim.");
    ImGui::PopTextWrapPos();
    edited |= ImGuiDraw::ColorEdit3("Color", component.Color);
    edited |= ImGuiDraw::Vec1("Intensity", component.Intensity, 0.01f, 0.0f, 100.0f);
    edited |= ImGuiDraw::ColorEdit3("Ambient", component.AmbientColor);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
      ImGui::SetTooltip("Light everything gets, whichever way it faces");
    edited |= ImGuiDraw::CheckBox("Cast Shadows", component.CastShadows);
    if (component.CastShadows) {
      edited |= ImGuiDraw::Vec1("Shadow Strength", component.ShadowStrength, 0.01f, 0.0f, 1.0f);
      if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
        ImGui::SetTooltip("How dark shadows are: 1 leaves only the ambient light, 0 none");
    }
    ImGui::TreePop();
  }
  return FinishComponent(selection, component, edited, header, "Directional Light");
}

bool DrawPointLightComponent(Entity selection) {
  CE_PROFILE_FUNCTION();
  if (!selection.HasComponent<PointLightComponent>())
    return false;
  auto &component = selection.GetComponent<PointLightComponent>();
  bool edited = false;
  auto header = BeginComponent(selection, "PointLight", component, edited);
  if (header.Open) {
    ImGui::Spacing();
    edited |= ImGuiDraw::ColorEdit3("Color", component.Color);
    edited |= ImGuiDraw::Vec1("Intensity", component.Intensity, 0.05f, 0.0f, 1000.0f);
    edited |= ImGuiDraw::Vec1("Range", component.Range, 0.05f, 0.01f, 1000.0f);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
      ImGui::SetTooltip("How far it reaches: it fades to nothing there");
    ImGui::TreePop();
  }
  return FinishComponent(selection, component, edited, header, "Point Light");
}

bool DrawSpotLightComponent(Entity selection) {
  CE_PROFILE_FUNCTION();
  if (!selection.HasComponent<SpotLightComponent>())
    return false;
  auto &component = selection.GetComponent<SpotLightComponent>();
  bool edited = false;
  auto header = BeginComponent(selection, "SpotLight", component, edited);
  if (header.Open) {
    ImGui::Spacing();
    edited |= ImGuiDraw::ColorEdit3("Color", component.Color);
    edited |= ImGuiDraw::Vec1("Intensity", component.Intensity, 0.05f, 0.0f, 1000.0f);
    edited |= ImGuiDraw::Vec1("Range", component.Range, 0.05f, 0.01f, 1000.0f);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
      ImGui::SetTooltip("How far it reaches: it fades to nothing there");
    if (ImGuiDraw::Vec1("Outer Angle", component.OuterAngle, 0.25f, 1.0f, 179.0f)) {
      component.InnerAngle = std::min(component.InnerAngle, component.OuterAngle);
      edited = true;
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
      ImGui::SetTooltip("The cone's full angle, in degrees: no light past it");
    edited |= ImGuiDraw::Vec1("Inner Angle", component.InnerAngle, 0.25f, 0.0f, component.OuterAngle);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
      ImGui::SetTooltip("Full light inside this angle, fading to none at the outer angle");
    ImGui::TreePop();
  }
  return FinishComponent(selection, component, edited, header, "Spot Light");
}

bool DrawCircleRendererComponent(Entity selection) {
  CE_PROFILE_FUNCTION();
  if (!selection.HasComponent<CircleRendererComponent>())
    return false;

  auto &component = selection.GetComponent<CircleRendererComponent>();
  bool edited = false;
  auto header = BeginComponent(selection, "CircleRenderer", component, edited);

  if (header.Open) {
    ImGui::Spacing();
    if (ImGuiDraw::ColorEdit4("Color", component.Color))
      edited = true;
    if (ImGuiDraw::Vec1("Thickness", component.Thickness, 0.025f, 0.f, 1.f))
      edited = true;
    if (ImGuiDraw::Vec1("Fade", component.Fade, 0.00025f, 0.f, 1.f))
      edited = true;
    ImGui::TreePop();
  }

  return FinishComponent(selection, component, edited, header, "Circle Renderer");
}

bool DrawCameraComponent(Entity selection) {
  CE_PROFILE_FUNCTION();
  if (!selection.HasComponent<CameraComponent>())
    return false;

  auto &component = selection.GetComponent<CameraComponent>();
  bool edited = false;
  auto header = BeginComponent(selection, "Camera", component, edited);

  if (header.Open) {
    ImGui::Spacing();
    auto &camera = component.Camera;

    static const char *projectionNames[] = {"Perspective", "Orthographic"};
    const int currentProjection = (int)camera.GetProjectionType();
    if (ImGui::BeginCombo("Projection", projectionNames[currentProjection])) {
      for (int i = 0; i < 2; i++) {
        const bool selected = currentProjection == i;
        if (ImGui::Selectable(projectionNames[i], selected)) {
          camera.SetProjectionType((SceneCamera::ProjectionType)i);
          edited = true;
        }
        if (selected) ImGui::SetItemDefaultFocus();
      }
      ImGui::EndCombo();
    }

    if (ImGuiDraw::CheckBox("Active", component.Active)) edited = true;
    if (ImGuiDraw::CheckBox("Primary Camera", component.Primary)) edited = true;

    const bool ortho = camera.GetProjectionType() == SceneCamera::ProjectionType::Orthographic;
    if (!ortho) {
      float vertFov = glm::degrees(camera.GetPerspectiveVerticalFov());
      if (ImGuiDraw::Vec1("Vertical FOV", vertFov)) { camera.SetPerspectiveVerticalFov(glm::radians(vertFov)); edited = true; }
      float nearClip = camera.GetPerspectiveNearClip();
      if (ImGuiDraw::Vec1("Near Clip", nearClip, .01f, 0.f)) { camera.SetPerspectiveNearClip(nearClip); edited = true; }
      float farClip = camera.GetPerspectiveFarClip();
      if (ImGuiDraw::Vec1("Far Clip", farClip, .01f, 0.f)) { camera.SetPerspectiveFarClip(farClip); edited = true; }
    } else {
      static std::vector<const char *> sizeModes = {"Units", "Pixels Per Unit"};
      int sizeModeSelection = (int)component.OrthoSizeMode;
      if (DrawEnumCombo("Size Mode", sizeModeSelection, sizeModes)) {
        component.OrthoSizeMode = (CameraSizeMode)sizeModeSelection;
        edited = true;
      }
      if (component.OrthoSizeMode == CameraSizeMode::PixelsPerUnit) {
        if (ImGuiDraw::Vec1("Pixels Per Unit", component.PixelsPerUnit, 1.0f, 1.0f, 10000.0f)) edited = true;
        ImGui::TextDisabled("World size = output height / pixels per unit.");
      } else {
        float size = camera.GetOrthographicSize();
        if (ImGuiDraw::Vec1("Size", size)) { camera.SetOrthographicSize(size); edited = true; }
      }
      float nearClip = camera.GetOrthographicNearClip();
      if (ImGuiDraw::Vec1("Near Clip", nearClip, .01f)) { camera.SetOrthographicNearClip(nearClip); edited = true; }
      float farClip = camera.GetOrthographicFarClip();
      if (ImGuiDraw::Vec1("Far Clip", farClip, .01f)) { camera.SetOrthographicFarClip(farClip); edited = true; }
    }

    ImGui::Separator();

    static std::vector<const char *> aspectModes = {"Match Viewport", "Ratio", "Pixels"};
    int sizeModeSelection = (int)component.AspectMode;
    if (DrawEnumCombo("Aspect", sizeModeSelection, aspectModes)) {
      component.AspectMode = (CameraAspectMode)sizeModeSelection;
      edited = true;
    }
    if (component.AspectMode == CameraAspectMode::Ratio) {
      struct Preset { const char *Name; float W, H; };
      static const Preset presets[] = {{"16:9", 16, 9}, {"16:10", 16, 10}, {"4:3", 4, 3},
                                       {"21:9", 21, 9}, {"3:2", 3, 2}, {"1:1", 1, 1}, {"9:16", 9, 16}};
      const char *current = "Custom";
      for (const auto &p : presets)
        if (p.W == component.AspectRatio.x && p.H == component.AspectRatio.y) current = p.Name;

      if (ImGui::BeginCombo("Ratio Preset", current)) {
        for (const auto &p : presets) {
          if (ImGui::Selectable(p.Name, p.W == component.AspectRatio.x && p.H == component.AspectRatio.y)) {
            component.AspectRatio = {p.W, p.H};
            edited = true;
          }
        }
        ImGui::EndCombo();
      }
      if (ImGuiDraw::Vec2("Ratio (W:H)", component.AspectRatio, 0.05f, 0.1f, 100.0f)) edited = true;
    }

    if (component.AspectMode == CameraAspectMode::Pixels) {
      if (ImGuiDraw::Vec2("Resolution", component.Resolution, 1.0f, 1.0f, 16384.0f)) {
        component.Resolution = glm::round(component.Resolution);
        edited = true;
      }
      if (ImGuiDraw::CheckBox("Integer Scaling", component.IntegerScaling)) edited = true;
      if (component.IntegerScaling) {
        if (ImGuiDraw::CheckBox("Stretch Fill", component.StretchFill)) edited = true;
        if (ImGui::IsItemHovered())
          ImGui::SetTooltip("When the output isn't a whole multiple of the resolution, fill it\n"
                            "anyway instead of leaving borders around the nearest smaller multiple");
      }
      ImGui::TextDisabled("Aspect %.3f", component.Resolution.x / std::max(component.Resolution.y, 1.0f));
    }

    if (ImGuiDraw::Vec4("Viewport Rect", component.ViewportRect, 0.005f, 0.0f, 1.0f)) edited = true;

    ImGui::Separator();

    static std::vector<const char *> clearModes = {"Solid Color", "Don't Clear"};
    int clearModeSelection = (int)component.ClearMode;
    if (DrawEnumCombo("Clear", clearModeSelection, clearModes)) {
      component.ClearMode = (CameraClearMode)clearModeSelection;
      edited = true;
    }
    if (component.ClearMode == CameraClearMode::SolidColor)
      if (ImGuiDraw::ColorEdit4("Background", component.BackgroundColor)) edited = true;
    ImGuiDraw::PropertyLabel("Culling Mask", "The render layers it draws (Project Settings > Layers)");
    edited |= ImGuiDraw::LayerMask("##CullingMask", component.CullingMask, Project::GetConfig().Layers.Render.data(), LayerSettings::kCount);

    ImGui::TreePop();
  }
  return FinishComponent(selection, component, edited, header, "Camera");
}

bool DrawRigidbody2DComponent(Entity selection) {
  CE_PROFILE_FUNCTION();
  if (!selection.HasComponent<Rigidbody2DComponent>())
    return false;

  auto &component = selection.GetComponent<Rigidbody2DComponent>();
  bool edited = false;
  auto header = BeginComponent(selection, "Rigidbody2D", component, edited);

  if (header.Open) {
    ImGui::Spacing();

    static std::vector<const char *> bodyTypes = {"Static", "Kinematic", "Dynamic"};
    int bodyTypeSelection = (int)component.Type;
    if (DrawEnumCombo("Body Type", bodyTypeSelection, bodyTypes)) {
      component.Type = (Rigidbody2DComponent::BodyType)bodyTypeSelection;
      edited = true;
    }

    if (ImGuiDraw::CheckBox("Fixed Rotation", component.FixedRotation))
      edited = true;

    ImGui::TreePop();
  }

  return FinishComponent(selection, component, edited, header, "Rigidbody2D");
}

// ---- 3D physics ------------------------------------------------------------------------------------

bool DrawRigidbody3DComponent(Entity selection) {
  CE_PROFILE_FUNCTION();
  if (!selection.HasComponent<Rigidbody3DComponent>())
    return false;
  auto &component = selection.GetComponent<Rigidbody3DComponent>();
  bool edited = false;
  auto header = BeginComponent(selection, "Rigidbody3D", component, edited);
  if (header.Open) {
    ImGui::Spacing();
    static std::vector<const char *> bodyTypes = {"Static", "Kinematic", "Dynamic"};
    int type = (int)component.Type;
    if (DrawEnumCombo("Body Type", type, bodyTypes)) {
      component.Type = (Rigidbody3DComponent::BodyType)type;
      edited = true;
    }
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
      ImGui::SetTooltip("Static: never moves. Kinematic: moved by code, pushes others. Dynamic: simulated");
    edited |= ImGuiDraw::Vec1("Gravity Scale", component.GravityScale, 0.01f, -10.0f, 10.0f);
    edited |= ImGuiDraw::Vec1("Linear Damping", component.LinearDamping, 0.01f, 0.0f, 10.0f);
    edited |= ImGuiDraw::Vec1("Angular Damping", component.AngularDamping, 0.01f, 0.0f, 10.0f);
    edited |= ImGuiDraw::CheckBox("Fixed Rotation", component.FixedRotation);
    edited |= ImGuiDraw::CheckBox("Continuous", component.Continuous);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
      ImGui::SetTooltip("For fast things (bullets): checked between steps so it can't pass through thin walls");
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextDisabled("Its colliders (Box, Sphere, Capsule, Mesh Collider 3D) give it its shape and mass.");
    ImGui::PopTextWrapPos();
    ImGui::TreePop();
  }
  if (edited)
    component.RuntimeDirty = true; // (while playing: the body is rebuilt with it)
  return FinishComponent(selection, component, edited, header, "Rigidbody3D");
}

namespace {
// What every 3D collider shows: trigger, offset, and its material.
bool DrawColliderMaterial(Collider3DMaterial &c) {
  bool edited = ImGuiDraw::CheckBox("Is Trigger", c.IsTrigger);
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
    ImGui::SetTooltip("Reports overlaps (OnTriggerEnter / Exit) instead of colliding");
  edited |= ImGuiDraw::Vec3("Offset", c.Offset, 0.01f);
  edited |= ImGuiDraw::Vec1("Density", c.Density, 0.01f, 0.0f, 1000.0f);
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
    ImGui::SetTooltip("Mass per cubic metre (with the shape's volume, its mass)");
  edited |= ImGuiDraw::Vec1("Friction", c.Friction, 0.01f, 0.0f, 2.0f);
  edited |= ImGuiDraw::Vec1("Restitution", c.Restitution, 0.01f, 0.0f, 1.0f);
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
    ImGui::SetTooltip("Bounciness: 0 none, 1 bounces back as fast as it came");
  return edited;
}
} // namespace

bool DrawBoxCollider3DComponent(Entity selection) {
  CE_PROFILE_FUNCTION();
  if (!selection.HasComponent<BoxCollider3DComponent>())
    return false;
  auto &component = selection.GetComponent<BoxCollider3DComponent>();
  bool edited = false;
  auto header = BeginComponent(selection, "BoxCollider3D", component, edited);
  if (header.Open) {
    ImGui::Spacing();
    edited |= ImGuiDraw::Vec3("Size", component.Size, 0.01f, 0.001f, 10000.0f);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
      ImGui::SetTooltip("Half its width, height and depth (0.5: a unit cube), times the object's scale");
    edited |= ImGuiDraw::Vec3("Rotation", component.Rotation, 0.5f);
    edited |= DrawColliderMaterial(component);
    ImGui::TreePop();
  }
  if (edited)
    component.RuntimeDirty = true;
  return FinishComponent(selection, component, edited, header, "BoxCollider3D");
}

bool DrawSphereCollider3DComponent(Entity selection) {
  CE_PROFILE_FUNCTION();
  if (!selection.HasComponent<SphereCollider3DComponent>())
    return false;
  auto &component = selection.GetComponent<SphereCollider3DComponent>();
  bool edited = false;
  auto header = BeginComponent(selection, "SphereCollider3D", component, edited);
  if (header.Open) {
    ImGui::Spacing();
    edited |= ImGuiDraw::Vec1("Radius", component.Radius, 0.01f, 0.001f, 10000.0f);
    edited |= DrawColliderMaterial(component);
    ImGui::TreePop();
  }
  if (edited)
    component.RuntimeDirty = true;
  return FinishComponent(selection, component, edited, header, "SphereCollider3D");
}

bool DrawCapsuleCollider3DComponent(Entity selection) {
  CE_PROFILE_FUNCTION();
  if (!selection.HasComponent<CapsuleCollider3DComponent>())
    return false;
  auto &component = selection.GetComponent<CapsuleCollider3DComponent>();
  bool edited = false;
  auto header = BeginComponent(selection, "CapsuleCollider3D", component, edited);
  if (header.Open) {
    ImGui::Spacing();
    edited |= ImGuiDraw::Vec1("Radius", component.Radius, 0.01f, 0.001f, 10000.0f);
    edited |= ImGuiDraw::Vec1("Half Height", component.HalfHeight, 0.01f, 0.0f, 10000.0f);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
      ImGui::SetTooltip("Half the distance between the end caps' centres, along the object's up (y)");
    edited |= DrawColliderMaterial(component);
    ImGui::TreePop();
  }
  if (edited)
    component.RuntimeDirty = true;
  return FinishComponent(selection, component, edited, header, "CapsuleCollider3D");
}

bool DrawMeshCollider3DComponent(Entity selection) {
  CE_PROFILE_FUNCTION();
  if (!selection.HasComponent<MeshCollider3DComponent>())
    return false;
  auto &component = selection.GetComponent<MeshCollider3DComponent>();
  bool edited = false;
  auto header = BeginComponent(selection, "MeshCollider3D", component, edited);
  if (header.Open) {
    ImGui::Spacing();
    edited |= DrawAssetSlot("Mesh", "The shape's mesh; empty: the Mesh Renderer's", component.Mesh, AssetType::Mesh, {}, "Mesh Renderer's");
    edited |= ImGuiDraw::CheckBox("Convex", component.Convex);
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal))
      ImGui::SetTooltip("Its convex hull (works on any body). Off: its exact triangles, for static bodies only\n"
                        "(a moving body uses the hull anyway)");
    edited |= DrawColliderMaterial(component);
    ImGui::TreePop();
  }
  if (edited)
    component.RuntimeDirty = true;
  return FinishComponent(selection, component, edited, header, "MeshCollider3D");
}

bool DrawBoxCollider2DComponent(Entity selection) {
  CE_PROFILE_FUNCTION();
  if (!selection.HasComponent<BoxCollider2DComponent>())
    return false;

  auto &component = selection.GetComponent<BoxCollider2DComponent>();
  bool edited = false;
  auto header = BeginComponent(selection, "BoxCollider2D", component, edited);

  if (header.Open) {
    ImGui::Spacing();

    if (ImGuiDraw::Vec2("Offset", component.Offset)) edited = true;
    if (ImGuiDraw::Vec2("Size", component.Size, 0.025f, 0.0001f, 100000.f)) edited = true;
    if (ImGuiDraw::Vec1("Rotation", component.Rotation, 0.025f, 0, 0)) edited = true;
    if (ImGuiDraw::CheckBox("Show Collider", component.ShowColliderBounds)) edited = true;
    if (ImGuiDraw::CheckBox("IsTrigger", component.IsTrigger)) edited = true;
    if (ImGuiDraw::Vec1("Density", component.Density, 0.025f, 0.0001f, 100000.f)) edited = true;
    if (ImGuiDraw::Vec1("Friction", component.Friction, 0.025f, 0.0001f, 100000.f)) edited = true;
    if (ImGuiDraw::Vec1("Restitution", component.Restitution, 0.025f, 0.0001f, 100000.f)) edited = true;
    if (ImGuiDraw::Vec1("Restitution Threshold", component.RestitutionThreshold, 0.025f, 0.0001f, 100000.f)) edited = true;

    ImGui::TreePop();
  }

  return FinishComponent(selection, component, edited, header, "BoxCollider2D");
}

bool DrawCircleCollider2DComponent(Entity selection) {
  CE_PROFILE_FUNCTION();
  if (!selection.HasComponent<CircleCollider2DComponent>())
    return false;

  auto &component = selection.GetComponent<CircleCollider2DComponent>();
  bool edited = false;
  auto header = BeginComponent(selection, "CircleCollider2D", component, edited);

  if (header.Open) {
    ImGui::Spacing();

    if (ImGuiDraw::Vec2("Offset", component.Offset)) edited = true;
    if (ImGuiDraw::Vec1("Radius", component.Radius, 0.025f, 0.0001f, 100000.f)) edited = true;
    if (ImGuiDraw::CheckBox("Show Collider", component.ShowColliderBounds)) edited = true;
    if (ImGuiDraw::Vec1("Density", component.Density, 0.025f, 0.0001f, 100000.f)) edited = true;
    if (ImGuiDraw::Vec1("Friction", component.Friction, 0.025f, 0.0001f, 100000.f)) edited = true;
    if (ImGuiDraw::Vec1("Restitution", component.Restitution, 0.025f, 0.0001f, 100000.f)) edited = true;
    if (ImGuiDraw::Vec1("Restitution Threshold", component.RestitutionThreshold, 0.025f, 0.0001f, 100000.f)) edited = true;

    ImGui::TreePop();
  }

  return FinishComponent(selection, component, edited, header, "CircleCollider2D");
}
void DrawRuntimeScriptVector(const ScriptField &field, const int &index,
                             void *elementPtr, Ref<Scene> context) {
  CE_PROFILE_FUNCTION();
  // Wrap the entire element drawing inside ImGui::BeginDisabled to block
  // interaction
  ImGui::BeginDisabled(true);
  switch (field.ElementType) {
    case DataType::Short: {
      int16_t val = *reinterpret_cast<int16_t *>(elementPtr);
      int intVal = static_cast<int>(val);
      ImGuiDraw::Int1("[" + std::to_string(index) + "]", intVal);
      break;
    }
    case DataType::UShort: {
      uint16_t val = *reinterpret_cast<uint16_t *>(elementPtr);
      int intVal = static_cast<int>(val);
      ImGuiDraw::Int1("[" + std::to_string(index) + "]", intVal);
      break;
    }
    case DataType::Int: {
      int32_t val = *reinterpret_cast<int32_t *>(elementPtr);
      int intVal = static_cast<int>(val);
      ImGuiDraw::Int1("[" + std::to_string(index) + "]", intVal);
      break;
    }
    case DataType::UInt: {
      uint32_t val = *reinterpret_cast<uint32_t *>(elementPtr);
      int intVal = static_cast<int>(val);
      ImGuiDraw::Int1("[" + std::to_string(index) + "]", intVal);
      break;
    }
    case DataType::Long: {
      int64_t val = *reinterpret_cast<int64_t *>(elementPtr);
      int intVal = static_cast<int>(val);
      ImGuiDraw::Int1("[" + std::to_string(index) + "]", intVal);
      break;
    }
    case DataType::ULong: {
      uint64_t val = *reinterpret_cast<uint64_t *>(elementPtr);
      int intVal = static_cast<int>(val);
      ImGuiDraw::Int1("[" + std::to_string(index) + "]", intVal);
      break;
    }
    case DataType::Float: {
      float val = *reinterpret_cast<float *>(elementPtr);
      ImGuiDraw::Vec1("[" + std::to_string(index) + "]", val);
      break;
    }
    case DataType::Double: {
      double val = *reinterpret_cast<double *>(elementPtr);
      float floatVal = static_cast<float>(val);
      ImGuiDraw::Vec1("[" + std::to_string(index) + "]", floatVal);
      break;
    }
    case DataType::Bool: {
      bool val = *reinterpret_cast<bool *>(elementPtr);
      ImGuiDraw::CheckBox("[" + std::to_string(index) + "]", val);
      break;
    }
    case DataType::Vector2: {
      glm::vec2 val = *reinterpret_cast<glm::vec2 *>(elementPtr);
      ImGuiDraw::Vec2("[" + std::to_string(index) + "]", val);
      break;
    }
    case DataType::Vector3: {
      glm::vec3 val = *reinterpret_cast<glm::vec3 *>(elementPtr);
      ImGuiDraw::Vec3("[" + std::to_string(index) + "]", val);
      break;
    }
    case DataType::Vector4: {
      glm::vec4 val = *reinterpret_cast<glm::vec4 *>(elementPtr);
      ImGuiDraw::Vec4("[" + std::to_string(index) + "]", val);
      break;
    }
    case DataType::Entity:
    CE_SCRIPT_COMPONENT_TYPES(CE_SCRIPT_COMPONENT_CASE) {
      uint64_t entityID = *reinterpret_cast<uint64_t *>(elementPtr);
      std::string labelName = (entityID != 0 && context)
        ? context->GetEntityByUUID(entityID).GetName()
        : "";
      labelName = labelName.empty() ? "(empty)" : labelName;
      labelName.append(" [" + std::to_string(index) + "]");

      ImGuiDraw::DataField("[" + std::to_string(index) + "]", labelName);
      break;
    }
    case DataType::Texture2D: {
    uint64_t assetID = *reinterpret_cast<uint64_t *>(elementPtr);
      std::string label = "";
      if (assetID != 0 && Project::GetActive() &&
        Project::GetActive()->GetEditorAssetManager()) {
        label = Project::GetActive()
          ->GetEditorAssetManager()
          ->GetMetaData(assetID)
          .AssetName;
      }
      label = label.empty() ? "(empty)" : label;
      label.append(" (" + field.TypeName + ")");
      ImGuiDraw::DataField("[" + std::to_string(index) + "]", label);
      break;
    }
    case DataType::AudioClip:
    case DataType::AnimationClip:
    case DataType::AnimatorController:
    case DataType::Prefab: {
      uint64_t assetID = *reinterpret_cast<uint64_t *>(elementPtr);
      std::string label = "";
      if (assetID != 0 && Project::GetActive() &&
        Project::GetActive()->GetEditorAssetManager()) {
        label = Project::GetActive()
          ->GetEditorAssetManager()
          ->GetMetaData(assetID)
          .AssetName;
      }
      label = label.empty() ? "(empty)" : label;
      label.append(" (" + field.TypeName + ")");
      ImGuiDraw::DataField("[" + std::to_string(index) + "]", label);
      break;
    }
    case DataType::ScriptComponent: {
      void *scriptMemory = *reinterpret_cast<void **>(elementPtr);

      uint64_t currentEntityID = 0;
      if (scriptMemory) {
        currentEntityID = *reinterpret_cast<uint64_t *>(scriptMemory);
      }

      std::string entityName = "";
      std::string label = "";

      if (currentEntityID != 0 && context &&
        context->GetEntityByUUID(currentEntityID)) {
        entityName = context->GetEntityByUUID(currentEntityID).GetName();
        label = "(" + entityName + ") ";
      }

      label = label.empty() ? "(empty) " : label;
      label.append(" (" + field.ElementTypeName + ") [" + std::to_string(index) +
                 "]");

      ImGuiDraw::DataField("[" + std::to_string(index) + "]", label);
      break;
    }
    default:
      break;
  }
  ImGui::EndDisabled();
}

bool DrawRuntimeScriptComponents(const ScriptField &field,
                                 Ref<ScriptInstance> scriptInstance,
                                 Ref<Scene> context) {
  CE_PROFILE_FUNCTION();
  switch (field.Type) {
    case DataType::Short: {
      int16_t data = scriptInstance->GetFieldData<int16_t>(field.Name);
      if (ImGuiDraw::Int1(field.Name, (int &)data)) {
        scriptInstance->SetFieldData(field.Name, data);
        return true;
      }
      break;
    }
    case DataType::UShort: {
      uint16_t data = scriptInstance->GetFieldData<uint16_t>(field.Name);
      if (ImGuiDraw::Int1(field.Name, (int &)data)) {
        scriptInstance->SetFieldData(field.Name, data);
        return true;
      }
      break;
    }
    case DataType::Int: {
      int32_t data = scriptInstance->GetFieldData<int32_t>(field.Name);
      if (DrawOptionsField(field.Settings.DisplayName.empty() ? field.Name : field.Settings.DisplayName, field.Settings, data)) {
        scriptInstance->SetFieldData(field.Name, data);
        return true;
      }
      if (!field.Settings.Options.empty())
        break;
      if (ImGuiDraw::Int1(field.Name, data)) {
        scriptInstance->SetFieldData(field.Name, data);
        return true;
      }
      break;
    }
    case DataType::UInt: {
      uint32_t data = scriptInstance->GetFieldData<uint32_t>(field.Name);
      if (ImGuiDraw::Int1(field.Name, (int &)data)) {
        scriptInstance->SetFieldData(field.Name, data);
        return true;
      }
      break;
    }
    case DataType::Long: {
      int64_t data = scriptInstance->GetFieldData<int64_t>(field.Name);
      if (ImGuiDraw::Int1(field.Name, (int &)data)) {
        scriptInstance->SetFieldData(field.Name, data);
        return true;
      }
      break;
    }
    case DataType::ULong: {
      uint64_t data = scriptInstance->GetFieldData<uint64_t>(field.Name);
      if (ImGuiDraw::Int1(field.Name, (int &)data)) {
        scriptInstance->SetFieldData(field.Name, data);
        return true;
      }
      break;
    }
    case DataType::Float: {
      float data = scriptInstance->GetFieldData<float>(field.Name);
      if (ImGuiDraw::Vec1(field.Name, data)) {
        scriptInstance->SetFieldData(field.Name, data);
        return true;
      }
      break;
    }
    case DataType::Double: {
      double data = scriptInstance->GetFieldData<double>(field.Name);
      if (ImGuiDraw::Vec1(field.Name, (float &)data)) {
        scriptInstance->SetFieldData(field.Name, data);
        return true;
      }
      break;
    }
    case DataType::String: {
      std::string *text = scriptInstance->GetStringField(field.Name);
      if (!text)
        break;
      const ScriptFieldSettings &settings = field.Settings;
      if (settings.Hidden)
        break;
      const bool changed = settings.TextAreaLines > 0
                               ? ImGuiDraw::MultiLineTextEdit(field.Name, *text,
                                                              ImGui::GetTextLineHeight() * settings.TextAreaLines +
                                                                  ImGui::GetStyle().FramePadding.y * 2.0f)
                               : ImGuiDraw::TextEdit(field.Name, *text);
      if (changed)
        ClampToMaxLength(*text, settings.MaxLength);
      return changed;
    }
    case DataType::Bool: {
      bool data = scriptInstance->GetFieldData<bool>(field.Name);
      if (ImGuiDraw::CheckBox(field.Name, data)) {
        scriptInstance->SetFieldData(field.Name, data);
        return true;
      }
      break;
    }
    case DataType::Vector2: {
      glm::vec2 data = scriptInstance->GetFieldData<glm::vec2>(field.Name);
      if (ImGuiDraw::Vec2(field.Name, data)) {
        scriptInstance->SetFieldData(field.Name, data);
        return true;
      }
      break;
    }
    case DataType::Vector3: {
      glm::vec3 data = scriptInstance->GetFieldData<glm::vec3>(field.Name);
      if (ImGuiDraw::Vec3(field.Name, data)) {
        scriptInstance->SetFieldData(field.Name, data);
        return true;
      }
      break;
    }
    case DataType::Vector4: {
      glm::vec4 data = scriptInstance->GetFieldData<glm::vec4>(field.Name);
      if (ImGuiDraw::Vec4(field.Name, data)) {
        scriptInstance->SetFieldData(field.Name, data);
        return true;
      }
      break;
    }
    case DataType::DynamicVector: {
      // Retrieve vector data live from the running script instance buffer
      VectorBuffer data = scriptInstance->GetVectorFieldData(field.Name);
      uint64_t count = data.GetCount();
      bool modified = false;

      if (count != 0) {
        if (ImGui::TreeNodeEx(field.Name.c_str(), ImGuiTreeNodeFlags_SpanAvailWidth)) {
          for (size_t i = 0; i < count; ++i) {
            void *elementPtr = data.GetElementPointer(i, field.ElementSize);
            if (elementPtr) {
              DrawRuntimeScriptVector(field, static_cast<int>(i), elementPtr, context);
            }
          }
          ImGui::TreePop();
        }
      } else {
        ImGuiDraw::StaticString(field.Name, "(empty)");
      }
      break;
    }
    case DataType::Entity:
    CE_SCRIPT_COMPONENT_TYPES(CE_SCRIPT_COMPONENT_CASE) {
      uint64_t data = scriptInstance->GetFieldData<uint64_t>(field.Name);
      std::string labelName = context->GetEntityByUUID(data).GetName();
      labelName = labelName.empty() ? "(empty)" : labelName;
      labelName.append(" (" + (IsComponentDataType(field.Type) ? DataTypeToString(field.Type) : std::string("Entity")) + ")");
      ImGuiDraw::DataField(field.Name, labelName);
      break;
    }
    case DataType::Texture2D: {
      uint64_t data = scriptInstance->GetFieldData<uint64_t>(field.Name);
      std::string labelName = Project::GetActive()
                                  ->GetEditorAssetManager()
                                  ->GetMetaData(data)
                                  .AssetName;
      labelName = labelName.empty() ? "(empty)" : labelName;
      labelName.append("(" + field.TypeName + ")");
      ImGuiDraw::DataField(field.Name, labelName);
      break;
    }
    case DataType::AudioClip:
    case DataType::AnimationClip:
    case DataType::AnimatorController:
    case DataType::Prefab: {
      uint64_t data = scriptInstance->GetFieldData<uint64_t>(field.Name);
      std::string labelName = Project::GetActive()
                                  ->GetEditorAssetManager()
                                  ->GetMetaData(data)
                                  .AssetName;
      labelName = labelName.empty() ? "(empty)" : labelName;
      labelName.append("(" + field.TypeName + ")");
      ImGuiDraw::DataField(field.Name, labelName);
      break;
    }
    case DataType::ScriptComponent: {
      uint64_t data = scriptInstance->GetFieldData<uint64_t>(field.Name);
      std::string label = "";
      std::string entityName = "";

      entityName = context->GetEntityByUUID(data).GetName();
      label = "(" + entityName + ") ";

      label = label.empty() ? "(empty) " : label + "(" + field.TypeName + ")";
      ImGuiDraw::DataField(field.Name, label);
      break;
    }
  }

  return false;
}
bool DrawEditTimeScriptVector(const ScriptField &field, const int &index,
                              void *elementPtr, Ref<Scene> context,
                              Entity selection) {
  CE_PROFILE_FUNCTION();
  bool interaction = false;
  switch (field.ElementType) {
    case DataType::Short: {
      int16_t *data = reinterpret_cast<int16_t *>(elementPtr);
      int16_t val = *data;
      if (ImGuiDraw::Int1("[" + std::to_string(index) + "]", (int &)val)) {
        *data = val;
        interaction = true;
      }
      break;
    }
    case DataType::UShort: {
      uint16_t *data = reinterpret_cast<uint16_t *>(elementPtr);
      uint16_t val = *data;
      if (ImGuiDraw::Int1("[" + std::to_string(index) + "]", (int &)val)) {
        *data = val;
        interaction = true;
      }
      break;
    }
    case DataType::Int: {
      int32_t *data = reinterpret_cast<int32_t *>(elementPtr);
      int32_t val = *data;
      if (ImGuiDraw::Int1("[" + std::to_string(index) + "]", (int &)val)) {
        *data = val;
        interaction = true;
      }
      break;
    }
    case DataType::UInt: {
      uint32_t *data = reinterpret_cast<uint32_t *>(elementPtr);
      uint32_t val = *data;
      if (ImGuiDraw::Int1("[" + std::to_string(index) + "]", (int &)val)) {
        *data = val;
        interaction = true;
      }
      break;
    }
    case DataType::Long: {
      int64_t *data = reinterpret_cast<int64_t *>(elementPtr);
      int64_t val = *data;
      if (ImGuiDraw::Int1("[" + std::to_string(index) + "]", (int &)val)) {
        *data = val;
        interaction = true;
      }
      break;
    }
    case DataType::ULong: {
      uint64_t *data = reinterpret_cast<uint64_t *>(elementPtr);
      uint64_t val = *data;
      if (ImGuiDraw::Int1("[" + std::to_string(index) + "]", (int &)val)) {
        *data = val;
        interaction = true;
      }
      break;
    }
    case DataType::Float: {
      float *data = reinterpret_cast<float *>(elementPtr);
      float val = *data;
      if (ImGuiDraw::Vec1("[" + std::to_string(index) + "]", val)) {
        *data = val;
        interaction = true;
      }
      break;
    }
    case DataType::Double: {
      double *data = reinterpret_cast<double *>(elementPtr);
      double val = *data;
      if (ImGuiDraw::Vec1("[" + std::to_string(index) + "]", (float &)val)) {
        *data = val;
        interaction = true;
      }
      break;
    }
    case DataType::Bool: {
      bool *data = reinterpret_cast<bool *>(elementPtr);
      bool val = *data;
      if (ImGuiDraw::CheckBox("[" + std::to_string(index) + "]", val)) {
        *data = val;
        interaction = true;
      }
      break;
    }
    case DataType::Vector2: {
      glm::vec2 *data = reinterpret_cast<glm::vec2 *>(elementPtr);
      glm::vec2 val = *data;
      if (ImGuiDraw::Vec2("[" + std::to_string(index) + "]", val)) {
        *data = val;
        interaction = true;
      }
      break;
    }
    case DataType::Vector3: {
      glm::vec3 *data = reinterpret_cast<glm::vec3 *>(elementPtr);
      glm::vec3 val = *data;
      if (ImGuiDraw::Vec3("[" + std::to_string(index) + "]", val)) {
        *data = val;
        interaction = true;
      }
      break;
    }
    case DataType::Vector4: {
      glm::vec4 *data = reinterpret_cast<glm::vec4 *>(elementPtr);
      glm::vec4 val = *data;
      if (ImGuiDraw::Vec4("[" + std::to_string(index) + "]", val)) {
        *data = val;
        interaction = true;
      }
      break;
    }
    case DataType::Entity:
    CE_SCRIPT_COMPONENT_TYPES(CE_SCRIPT_COMPONENT_CASE) {
      uint64_t *entityIDPtr = reinterpret_cast<uint64_t *>(elementPtr);
      uint64_t entityID = *entityIDPtr;

      std::string labelName = (entityID != 0 && context)
        ? context->GetEntityByUUID(entityID).GetName()
        : "";
      labelName = labelName.empty() ? "(empty)" : labelName;

      ImGuiDraw::DataField("[" + std::to_string(index) + "]", labelName);
      if (ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload *payload =
          AcceptEntityPayload(context, field.ElementType)) {
          UUID droppedEntityID = *(UUID *)payload->Data;
          *entityIDPtr = droppedEntityID.uuid();
          interaction = true;
        }
        ImGui::EndDragDropTarget();
      }
      break;
    }
    case DataType::Texture2D: {
      uint64_t *assetIDPtr = reinterpret_cast<uint64_t *>(elementPtr);
      uint64_t assetID = *assetIDPtr;

      std::string label = "";
      if (assetID != 0 && Project::GetActive() &&
        Project::GetActive()->GetEditorAssetManager()) {
        label = Project::GetActive()
          ->GetEditorAssetManager()
          ->GetMetaData(assetID)
          .AssetName;
      }
      label = label.empty() ? "(empty)" : label;
      label.append(" [" + std::to_string(index) + "]");

      ImGuiDraw::DataField("[" + std::to_string(index) + "]", label);
      if (ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload *payload = ImGui::AcceptDragDropPayload("ASSET_BROWSER_ITEM")) {
          const char *raw_str = static_cast<const char *>(payload->Data);
          size_t len = static_cast<size_t>(payload->DataSize);
          if (len > 0 && raw_str[len - 1] == '\0') {
            --len;
          }

          std::string_view sv(raw_str, len);
          unsigned long value = 0;
          auto [ptr, ec] = std::from_chars(sv.data(), sv.data() + sv.size(), value);
          bool isAsset = (ec == std::errc() && ptr == sv.data() + sv.size());

          auto assetManager = Project::GetActive()->GetEditorAssetManager();
          if (!isAsset || !assetManager->IsAssetHandleValid(value)) {
            ImGui::EndDragDropTarget();
            break;
          }

          const Asset::MetaData &metaData = assetManager->GetMetaData(value);

          if (metaData.Type == AssetType::Texture2D) {
            *assetIDPtr = value;
            interaction = true;
          }
        }
        ImGui::EndDragDropTarget();
      }
      break;
    }
    case DataType::AudioClip:
    case DataType::AnimationClip:
    case DataType::AnimatorController:
    case DataType::Prefab: {
      uint64_t *assetIDPtr = reinterpret_cast<uint64_t *>(elementPtr);
      uint64_t assetID = *assetIDPtr;

      std::string label = "";
      if (assetID != 0 && Project::GetActive() &&
        Project::GetActive()->GetEditorAssetManager()) {
        label = Project::GetActive()
          ->GetEditorAssetManager()
          ->GetMetaData(assetID)
          .AssetName;
      }
      label = label.empty() ? "(empty)" : label;
      label.append(" [" + std::to_string(index) + "]");

      ImGuiDraw::DataField("[" + std::to_string(index) + "]", label);
      if (ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload *payload = ImGui::AcceptDragDropPayload("ASSET_BROWSER_ITEM")) {
          const char *raw_str = static_cast<const char *>(payload->Data);
          size_t len = static_cast<size_t>(payload->DataSize);
          if (len > 0 && raw_str[len - 1] == '\0') {
            --len;
          }

          std::string_view sv(raw_str, len);
          unsigned long value = 0;
          auto [ptr, ec] = std::from_chars(sv.data(), sv.data() + sv.size(), value);
          bool isAsset = (ec == std::errc() && ptr == sv.data() + sv.size());

          auto assetManager = Project::GetActive()->GetEditorAssetManager();
          if (!isAsset || !assetManager->IsAssetHandleValid(value)) {
            ImGui::EndDragDropTarget();
            break;
          }

          const Asset::MetaData &metaData = assetManager->GetMetaData(value);

          if (metaData.Type == AssetTypeOfField(field.ElementType)) {
            *assetIDPtr = value;
            interaction = true;
          }
        }
        ImGui::EndDragDropTarget();
      }

      break;
    }
    case DataType::ScriptComponent: {
      uint64_t *currentEntityID = reinterpret_cast<uint64_t *>(elementPtr);

      std::string entityName = "";
      std::string label = "";

      if (*currentEntityID != 0 && context &&
        context->GetEntityByUUID(*currentEntityID)) {
        entityName = context->GetEntityByUUID(*currentEntityID).GetName();
        label = "(" + entityName + ") ";
      }

      label = label.empty() ? "(empty)" : label;
      label.append(" (" + field.ElementTypeName + ")");
      // 1. Peek at the active drag payload to see if it matches this script type
      bool isValidDragTarget = false;
      if (const ImGuiPayload *activePayload = ImGui::GetDragDropPayload()) {
        if (activePayload->IsDataType("SCENE_HIERARCHY_ITEM") &&
          activePayload->Data) {
          UUID draggedID = *(UUID *)activePayload->Data;
          Entity draggedEntity = context->GetEntityByUUID(draggedID);

          // Note: Ensure 'selection' is passed into DrawEditTimeScriptVector if
          // you need it, or omit selection check if not required here.
          if (draggedEntity &&
            draggedEntity.HasComponent<ScriptComponentContainer>()) {
            auto &scc = draggedEntity.GetComponent<ScriptComponentContainer>();
            for (auto &script : scc.Scripts) {
              if (script.ClassName == field.ElementTypeName) {
                isValidDragTarget = true;
                break;
              }
            }
          }
        }
      }

      // 2. Apply visual highlight if a valid entity is being dragged over it
      if (isValidDragTarget) {
        ImGui::PushStyleColor(ImGuiCol_FrameBg,
                            EditorTheme::DropValid);
      }

      // Draw ONCE using the index label
      ImGuiDraw::DataField("[" + std::to_string(index) + "]", label);

      if (isValidDragTarget) {
        ImGui::PopStyleColor();
      }

      // 3. Handle the drop acceptance with type validation
      if (ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload *payload =
          ImGui::AcceptDragDropPayload("SCENE_HIERARCHY_ITEM")) {
          UUID droppedEntityID = *(UUID *)payload->Data;
          Entity droppedEntity = context->GetEntityByUUID(droppedEntityID);

          if (droppedEntity) {
            bool matchesScript = false;
            if (droppedEntity.HasComponent<ScriptComponentContainer>()) {
              auto &scc = droppedEntity.GetComponent<ScriptComponentContainer>();
              for (auto &script : scc.Scripts) {
                if (script.ClassName == field.ElementTypeName) {
                  matchesScript = true;
                  break;
                }
              }
            }
            if (matchesScript) {
              *currentEntityID = droppedEntityID.uuid();
              interaction = true;
            }
          }
        }
        ImGui::EndDragDropTarget();
      }
      break;
    }
    default:
      break;
  }
  return interaction;
}

static bool DrawEditTimeScriptField(const UUID &fieldID, const ScriptField &field,
                                  Ref<Scene> context, Entity selection,
                                  FieldMap &fieldMap) {
  CE_PROFILE_FUNCTION();
  bool hasInstance = (fieldMap.find(fieldID) != fieldMap.end());

  // The name shown: CE_FIELD's DisplayName, else the variable's.
  const std::string fieldLabel = field.Settings.DisplayName.empty() ? field.Name : field.Settings.DisplayName;
  const ScriptFieldSettings &settings = field.Settings;

  auto getOrCreateInstance = [&]() -> ScriptFieldInstance & {
    if (!hasInstance) {
      ScriptFieldInstance &sfi = fieldMap[fieldID];
      sfi.Field = field;
      if (field.Type == DataType::String) {
        sfi.StringData = field.DefaultString();
      } else if (field.IsVector) {
        sfi.VectorData = VectorBuffer(field.DefaultValue);
      } else {
        sfi.TrivialData.Allocate(field.Size);
        if (!field.DefaultValue.empty()) {
          sfi.SetValue(field.DefaultValue);
        }
      }
      hasInstance = true;
    }
    return fieldMap[fieldID];
  };

  switch (field.Type) {
    case DataType::Short: {
      int16_t data = hasInstance ? fieldMap[fieldID].GetValue<int16_t>()
        : (!field.DefaultValue.empty()
        ? *(int16_t *)field.DefaultValue.data()
        : 0);
      if (ImGuiDraw::Int1(fieldLabel, (int &)data, 1, settings.HasRange ? (int)settings.RangeMin : 0, settings.HasRange ? (int)settings.RangeMax : 0)) {
        getOrCreateInstance().SetValue(data);
        return true;
      }
      break;
    }
    case DataType::UShort: {
      uint16_t data = hasInstance ? fieldMap[fieldID].GetValue<uint16_t>()
        : (!field.DefaultValue.empty()
        ? *(uint16_t *)field.DefaultValue.data()
        : 0);
      if (ImGuiDraw::Int1(fieldLabel, (int &)data, 1, settings.HasRange ? (int)settings.RangeMin : 0, settings.HasRange ? (int)settings.RangeMax : 0)) {
        getOrCreateInstance().SetValue(data);
        return true;
      }
      break;
    }
    case DataType::Int: {
      int32_t data = hasInstance ? fieldMap[fieldID].GetValue<int32_t>()
        : (!field.DefaultValue.empty()
        ? *(int32_t *)field.DefaultValue.data()
        : 0);
      if (DrawOptionsField(fieldLabel, settings, data)) {
        getOrCreateInstance().SetValue(data);
        return true;
      }
      if (!settings.Options.empty())
        break;
      if (ImGuiDraw::Int1(fieldLabel, (int &)data, 1, settings.HasRange ? (int)settings.RangeMin : 0, settings.HasRange ? (int)settings.RangeMax : 0)) {
        getOrCreateInstance().SetValue(data);
        return true;
      }
      break;
    }
    case DataType::UInt: {
      uint32_t data = hasInstance ? fieldMap[fieldID].GetValue<uint32_t>()
        : (!field.DefaultValue.empty()
        ? *(uint32_t *)field.DefaultValue.data()
        : 0);
      if (ImGuiDraw::Int1(fieldLabel, (int &)data, 1, settings.HasRange ? (int)settings.RangeMin : 0, settings.HasRange ? (int)settings.RangeMax : 0)) {
        getOrCreateInstance().SetValue(data);
        return true;
      }
      break;
    }
    case DataType::Long: {
      int64_t data = hasInstance ? fieldMap[fieldID].GetValue<int64_t>()
        : (!field.DefaultValue.empty()
        ? *(int64_t *)field.DefaultValue.data()
        : 0);
      if (ImGuiDraw::Int1(fieldLabel, (int &)data, 1, settings.HasRange ? (int)settings.RangeMin : 0, settings.HasRange ? (int)settings.RangeMax : 0)) {
        getOrCreateInstance().SetValue(data);
        return true;
      }
      break;
    }
    case DataType::ULong: {
      uint64_t data = hasInstance ? fieldMap[fieldID].GetValue<uint64_t>()
        : (!field.DefaultValue.empty()
        ? *(uint64_t *)field.DefaultValue.data()
        : 0);
      if (ImGuiDraw::Int1(fieldLabel, (int &)data, 1, settings.HasRange ? (int)settings.RangeMin : 0, settings.HasRange ? (int)settings.RangeMax : 0)) {
        getOrCreateInstance().SetValue(data);
        return true;
      }
      break;
    }
    case DataType::Float: {
      float data = hasInstance ? fieldMap[fieldID].GetValue<float>()
        : (!field.DefaultValue.empty()
        ? *(float *)field.DefaultValue.data()
        : 0.0f);
      bool changed;
      if (settings.HasRange) { // CE_FIELD(..., Editor::Range(min, max))
        ImGui::PushID(fieldLabel.c_str());
        ImGuiDraw::PropertyLabel(fieldLabel);
        changed = ImGui::SliderFloat("##v", &data, settings.RangeMin, settings.RangeMax);
        ImGui::PopID();
      } else {
        changed = ImGuiDraw::Vec1(fieldLabel, data);
      }
      if (changed) {
        getOrCreateInstance().SetValue(data);
        return true;
      }
      break;
    }
    case DataType::Double: {
      double data = hasInstance ? fieldMap[fieldID].GetValue<double>()
        : (!field.DefaultValue.empty()
        ? *(double *)field.DefaultValue.data()
        : 0.0);
      if (ImGuiDraw::Vec1(fieldLabel, (float &)data)) {
        getOrCreateInstance().SetValue(data);
        return true;
      }
      break;
    }
    case DataType::String: {
      std::string text = hasInstance ? fieldMap[fieldID].StringData : field.DefaultString();
      const bool changed = settings.TextAreaLines > 0 // CE_FIELD(..., Editor::TextArea(lines))
                               ? ImGuiDraw::MultiLineTextEdit(fieldLabel, text,
                                                              ImGui::GetTextLineHeight() * settings.TextAreaLines +
                                                                  ImGui::GetStyle().FramePadding.y * 2.0f)
                               : ImGuiDraw::TextEdit(fieldLabel, text);
      if (changed) {
        ClampToMaxLength(text, settings.MaxLength); // CE_FIELD(..., Editor::MaxLength(n))
        getOrCreateInstance().StringData = text;
        return true;
      }
      break;
    }
    case DataType::Bool: {
      bool data = hasInstance ? fieldMap[fieldID].GetValue<bool>()
        : (!field.DefaultValue.empty()
        ? *(bool *)field.DefaultValue.data()
        : false);
      if (ImGuiDraw::CheckBox(fieldLabel, data)) {
        getOrCreateInstance().SetValue(data);
        return true;
      }
      break;
    }
    case DataType::Vector2: {
      glm::vec2 data = hasInstance
        ? fieldMap[fieldID].GetValue<glm::vec2>()
        : (!field.DefaultValue.empty()
        ? *(glm::vec2 *)field.DefaultValue.data()
        : glm::vec2(0.0f));
      if (ImGuiDraw::Vec2(fieldLabel, data)) {
        getOrCreateInstance().SetValue(data);
        return true;
      }
      break;
    }
    case DataType::Vector3: {
      glm::vec3 data = hasInstance
        ? fieldMap[fieldID].GetValue<glm::vec3>()
        : (!field.DefaultValue.empty()
        ? *(glm::vec3 *)field.DefaultValue.data()
        : glm::vec3(0.0f));
      if (ImGuiDraw::Vec3(fieldLabel, data)) {
        getOrCreateInstance().SetValue(data);
        return true;
      }
      break;
    }
    case DataType::Vector4: {
      glm::vec4 data = hasInstance
        ? fieldMap[fieldID].GetValue<glm::vec4>()
        : (!field.DefaultValue.empty()
        ? *(glm::vec4 *)field.DefaultValue.data()
        : glm::vec4(0.0f));
      if (ImGuiDraw::Vec4(fieldLabel, data)) {
        getOrCreateInstance().SetValue(data);
        return true;
      }
      break;
    }
    case DataType::DynamicVector: {
      VectorBuffer data = hasInstance ? fieldMap[fieldID].VectorData
        : (!field.DefaultValue.empty()
        ? VectorBuffer(field.DefaultValue)
        : VectorBuffer());

      uint64_t count = data.GetCount();
      bool interacted = false;
      if (count != 0) {
        std::string label = fieldLabel;
        if (ImGui::TreeNodeEx(label.c_str(), ImGuiTreeNodeFlags_SpanAvailWidth)) {
          for (size_t i = 0; i < count; ++i) {
            void *elementPtr = data.GetElementPointer(i, field.ElementSize);
            if (elementPtr &&
              DrawEditTimeScriptVector(field, i, elementPtr, context,
                                       selection)) {
              getOrCreateInstance().SetVectorValue(data.Data);
              interacted = true;
            }
          }

          ImGui::TreePop();
        }
      } else {
        ImGuiDraw::StaticString(fieldLabel, "(empty)");
      }

      float buttonWidth = 20.0f;
      float spacing = 4.0f;
      float totalWidth = (buttonWidth * 2.0f) + spacing;

      ImGui::SetCursorPosX(ImGui::GetCursorPosX() +
                           ImGui::GetContentRegionAvail().x - totalWidth);

      if (ImGui::Button("+", ImVec2(buttonWidth, 0))) {
        data.PushBackDefault(field.ElementSize);
        getOrCreateInstance().SetVectorValue(data.Data);
        return true;
      }

      ImGui::SameLine(0.0f, spacing);
      ImGui::BeginDisabled(count == 0);
      if (ImGui::Button("-", ImVec2(buttonWidth, 0))) {
        data.PopBack(field.ElementSize);
        getOrCreateInstance().SetVectorValue(data.Data);
        return true;
      }
      ImGui::EndDisabled();
      return interacted;
      break;
    }
    case DataType::Entity:
    CE_SCRIPT_COMPONENT_TYPES(CE_SCRIPT_COMPONENT_CASE) {
      uint64_t entityID = hasInstance
        ? fieldMap[fieldID].GetValue<uint64_t>()
        : (!field.DefaultValue.empty()
        ? *(uint64_t *)field.DefaultValue.data()
        : 0);
      std::string labelName = (entityID != 0 && context)
        ? context->GetEntityByUUID(entityID).GetName()
        : "";
      labelName = labelName.empty() ? "(empty)" : labelName;
      labelName.append(" (" + field.TypeName + ")");

      ImGuiDraw::DataField(fieldLabel, labelName);
      bool interacted = false;
      if (ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload *payload =
          AcceptEntityPayload(context, field.Type)) {
          UUID droppedEntityID = *(UUID *)payload->Data;
          getOrCreateInstance().SetValue(droppedEntityID.uuid());
          interacted = true;
        }
        ImGui::EndDragDropTarget();
      }
      return interacted;
      break;
    }
    case DataType::Texture2D: {
      uint64_t assetID = hasInstance
        ? fieldMap[fieldID].GetValue<uint64_t>()
        : (!field.DefaultValue.empty()
        ? *(uint64_t *)field.DefaultValue.data()
        : 0);
      std::string label = "";
      if (assetID != 0 && Project::GetActive() &&
        Project::GetActive()->GetEditorAssetManager()) {
        label = Project::GetActive()
          ->GetEditorAssetManager()
          ->GetMetaData(assetID)
          .AssetName;
      }
      label = label.empty() ? "(empty)" : label;
      label.append(" (" + field.TypeName + ")");

      ImGuiDraw::DataField(fieldLabel, label);
      bool interacted = false;
      if (ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload *payload =
          ImGui::AcceptDragDropPayload("ASSET_BROWSER_ITEM")) {
          const char *raw_str = static_cast<const char *>(payload->Data);
          size_t len = static_cast<size_t>(payload->DataSize);
          if (len > 0 && raw_str[len - 1] == '\0') {
            --len;
          }

          std::string_view sv(raw_str, len);
          unsigned long value = 0;
          auto [ptr, ec] = std::from_chars(sv.data(), sv.data() + sv.size(), value);
          bool isAsset = (ec == std::errc() && ptr == sv.data() + sv.size());

          auto assetManager = Project::GetActive()->GetEditorAssetManager();
          if (!isAsset || !assetManager->IsAssetHandleValid(value)) {
            ImGui::EndDragDropTarget();
            break;
          }

          const Asset::MetaData &metaData = assetManager->GetMetaData(value);

          if (metaData.Type == AssetType::Texture2D) {
            getOrCreateInstance().SetValue(value);
            interacted = true;
          }
        }
        ImGui::EndDragDropTarget();
      }
      return interacted;
      break;
    }
    case DataType::AudioClip:
    case DataType::AnimationClip:
    case DataType::AnimatorController:
    case DataType::Prefab: {
      uint64_t assetID = hasInstance
        ? fieldMap[fieldID].GetValue<uint64_t>()
        : (!field.DefaultValue.empty()
        ? *(uint64_t *)field.DefaultValue.data()
        : 0);
      std::string label = "";
      if (assetID != 0 && Project::GetActive() &&
        Project::GetActive()->GetEditorAssetManager()) {
        label = Project::GetActive()
          ->GetEditorAssetManager()
          ->GetMetaData(assetID)
          .AssetName;
      }
      label = label.empty() ? "(empty)" : label;
      label.append(" (" + field.TypeName + ")");

      ImGuiDraw::DataField(fieldLabel, label);
      bool interacted = false;
      if (ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload *payload = ImGui::AcceptDragDropPayload("ASSET_BROWSER_ITEM")) {
          const char *raw_str = static_cast<const char *>(payload->Data);
          size_t len = static_cast<size_t>(payload->DataSize);
          if (len > 0 && raw_str[len - 1] == '\0') {
            --len;
          }

          std::string_view sv(raw_str, len);
          unsigned long value = 0;
          auto [ptr, ec] = std::from_chars(sv.data(), sv.data() + sv.size(), value);
          bool isAsset = (ec == std::errc() && ptr == sv.data() + sv.size());

          auto assetManager = Project::GetActive()->GetEditorAssetManager();
          if (!isAsset || !assetManager->IsAssetHandleValid(value)) {
            ImGui::EndDragDropTarget();
            break;
          }

          const Asset::MetaData &metaData = assetManager->GetMetaData(value);

          if (metaData.Type == AssetTypeOfField(field.Type)) {
            getOrCreateInstance().SetValue(value);
            interacted = true;
          }
        }
        ImGui::EndDragDropTarget();
      }
      return interacted;
      break;
    }
    case DataType::ScriptComponent: {
      uint64_t currentEntityID =
        hasInstance ? fieldMap[fieldID].GetValue<uint64_t>()
        : (!field.DefaultValue.empty()
        ? *(uint64_t *)field.DefaultValue.data()
        : 0);

      std::string label = "";
      std::string entityName = "";

      if (currentEntityID != 0 && context->GetEntityByUUID(currentEntityID)) {
        entityName = context->GetEntityByUUID(currentEntityID).GetName();
        label = "(" + entityName + ") ";
      }

      label = label.empty() ? "(empty) " : label;
      label.append("(" + field.TypeName + ")");

      bool isValidDragTarget = false;
      if (const ImGuiPayload *activePayload = ImGui::GetDragDropPayload()) {
        if (activePayload->IsDataType("SCENE_HIERARCHY_ITEM") &&
          activePayload->Data) {
          UUID draggedID = *(UUID *)activePayload->Data;
          Entity draggedEntity = context->GetEntityByUUID(draggedID);

          if (draggedEntity &&
            draggedEntity.HasComponent<ScriptComponentContainer>() &&
            draggedEntity.GetUUID() != selection.GetUUID()) {
            auto &scc = draggedEntity.GetComponent<ScriptComponentContainer>();
            for (auto &script : scc.Scripts) {
              if (script.ClassName == field.TypeName) {
                isValidDragTarget = true;
                break;
            }
            }
          }
        }
      }

      if (isValidDragTarget) {
        ImGui::PushStyleColor(ImGuiCol_FrameBg,
                              EditorTheme::DropValid);
      }

      ImGuiDraw::DataField(fieldLabel, label);

      if (isValidDragTarget) {
        ImGui::PopStyleColor();
      }

      bool interacted = false;
      if (ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload *payload =
          ImGui::AcceptDragDropPayload("SCENE_HIERARCHY_ITEM")) {
          UUID droppedEntityID = *(UUID *)payload->Data;
          Entity droppedEntity = context->GetEntityByUUID(droppedEntityID);

          if (droppedEntity) {
            bool matchesScript = false;
            if (droppedEntity.HasComponent<ScriptComponentContainer>()) {
              auto &scc = droppedEntity.GetComponent<ScriptComponentContainer>();
              for (auto &script : scc.Scripts) {
                if (script.ClassName == field.TypeName) {
                  matchesScript = true;
                  break;
                }
              }
            }

            if (matchesScript) {
              getOrCreateInstance().SetValue(droppedEntityID);
              interacted = true;
            }
          }
        }
        ImGui::EndDragDropTarget();
      }
      return interacted;
      break;
    }
  }
  return false;
}

// One script field in the inspector, with its CE_FIELD settings (see the script core's Editor.h)
// applied around it.
bool DrawEditTimeScriptComponents(const UUID &fieldID, const ScriptField &field, Ref<Scene> context,
                                  Entity selection, FieldMap &fieldMap) {
  CE_PROFILE_FUNCTION();
  const ScriptFieldSettings &settings = field.Settings;
  if (settings.Hidden)
    return false;
  if (settings.SpaceAbove > 0.0f)
    ImGui::Dummy(ImVec2(0.0f, settings.SpaceAbove));
  if (!settings.Header.empty())
    ImGui::SeparatorText(settings.Header.c_str());
  ImGui::BeginDisabled(settings.ReadOnly);
  const bool changed = DrawEditTimeScriptField(fieldID, field, context, selection, fieldMap);
  ImGui::EndDisabled();
  if (!settings.Tooltip.empty() && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
    ImGui::SetTooltip("%s", settings.Tooltip.c_str());
  return changed;
}

bool DrawScriptComponent(Entity selection) {
  CE_PROFILE_FUNCTION();
  if (!selection.HasComponent<ScriptComponentContainer>()) {
    return false;
  }

  auto &component = selection.GetComponent<ScriptComponentContainer>();

  const ImGuiTreeNodeFlags treeNodeFlags =
    ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_Framed |
    ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_AllowItemOverlap |
    ImGuiTreeNodeFlags_FramePadding;

  auto &scriptEngine = ScriptEngine::GetMutable();
  auto context = scriptEngine.GetSceneContext();

  int idx = 0;

  std::vector<int> scriptsToRemove;
  bool interacted = false;

  for (auto &sc : component.Scripts) {
    int currentIdx = idx++;
    ImGui::PushID(currentIdx);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2{8.0f, 5.0f});
    ImGui::PushStyleColor(ImGuiCol_Header, EditorTheme::Header);
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, EditorTheme::HeaderHovered);
    ImGui::PushStyleColor(ImGuiCol_HeaderActive, EditorTheme::HeaderActive);


    Entity scriptSource = sc.PrefabDirty && PrefabManager::TracksOverrides(selection)
                              ? PrefabManager::FindPrefabCounterpart(selection)
                              : Entity{};
    const bool canRevertScript =
        scriptSource && scriptSource.HasComponent<ScriptComponentContainer>() &&
        std::any_of(scriptSource.GetComponent<ScriptComponentContainer>().Scripts.begin(),
                    scriptSource.GetComponent<ScriptComponentContainer>().Scripts.end(),
                    [&](const ScriptComponent &p) { return p.ScriptID == sc.ScriptID; });
    // The script's CE_CONTEXT_MENU actions go in its header menu.
    const auto &contextActions = scriptEngine.GetContextMenuActions(sc.ClassName);
    std::vector<std::string> contextLabels;
    for (const auto &action : contextActions)
      contextLabels.push_back(action.Label);
    s_HeaderExtraItems = &contextLabels;
    // Another script's Required(...) may hold this one in place.
    const std::string scriptRequiredBy = ScriptRequirements::RequiredBy(selection, sc.ClassName);
    s_HeaderRequiredBy = scriptRequiredBy;
    auto header = DrawComponentHeader("Script", typeid(ScriptComponentContainer).hash_code(),
                                      sc.PrefabDirty, sc.EditDirty, PrefabManager::TracksOverrides(selection),
                                      true, canRevertScript);
    s_HeaderRequiredBy.clear();
    s_HeaderExtraItems = nullptr;
    if (!scriptRequiredBy.empty())
      header.Remove = header.Reset = false; // (a reset empties its class)
    const std::string chosenAction = header.Extra >= 0 ? contextActions[header.Extra].Method : std::string();
    if (header.Revert) {
      // This script's settings and field values back to the prefab's.
      for (const ScriptComponent &p : scriptSource.GetComponent<ScriptComponentContainer>().Scripts)
        if (p.ScriptID == sc.ScriptID)
          sc = p;
      sc.PrefabDirty = false;
      sc.EditDirty = true;
      ScriptEngine::GetMutable().CopyScriptFieldsFor(scriptSource, selection, sc.ScriptID);
      selection.GetScene()->MarkDirty();
      interacted = true;
    }
    if (header.Reset) {
      sc = ScriptComponent();
      interacted = true;
    }
    if (header.Remove) {
      scriptsToRemove.push_back(currentIdx);
      interacted = true;
    }

    const bool open = header.Open;
    ImGui::PopStyleColor(3);
    ImGui::PopStyleVar();


    if (open) {
      ImGui::Spacing();
      const auto &entityClasses = scriptEngine.GetScriptClasses();

      // Every class but those the object's other scripts already are (from the scripts
      // themselves: a kept list of names went stale when a script was removed or changed).
      std::vector<std::string> classes = {"##EmptyScriptField"};
      for (auto &[_, scriptClass] : entityClasses) {
        std::string className = scriptClass->GetClassName();
        bool taken = false;
        for (size_t other = 0; other < component.Scripts.size(); ++other)
          if ((int)other != currentIdx && component.Scripts[other].ClassName == className)
            taken = true;
        if (!taken)
          classes.push_back(className);
      }

      std::sort(classes.begin(), classes.end());

      std::string prevClassName = sc.ClassName;
      // Held in place by another script's Required: its class can't change either.
      ImGui::BeginDisabled(!scriptRequiredBy.empty());
      const bool classChanged = ImGuiDraw::Combo("Script", sc.ClassName, classes);
      ImGui::EndDisabled();
      if (!scriptRequiredBy.empty() && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("Required by %s", scriptRequiredBy.c_str());
      if (classChanged) {
        interacted = true;

        // The empty entry is a placeholder, not a class name.
        if (sc.ClassName == "##EmptyScriptField")
          sc.ClassName.clear();

        if (prevClassName != sc.ClassName) {
          // Replace the old name in place. (The loop used to erase and push_back while still
          // iterating, which invalidated the iterator.)
          auto &loaded = component.LoadedScriptNames;
          auto it = std::find(loaded.begin(), loaded.end(), prevClassName);
          if (it != loaded.end()) {
            if (sc.ClassName.empty())
              loaded.erase(it);
            else
              *it = sc.ClassName;
          } else if (!sc.ClassName.empty()) {
            loaded.push_back(sc.ClassName); // a slot that was empty: now this class is taken
          }
          sc.ScriptID = sc.ClassName.empty() ? 0 : Hash::GenerateFNVHash(sc.ClassName);
        }
      }

      bool scriptClassExists =
        scriptEngine.ScriptClassExists(sc.ClassName.c_str());
      bool sceneRunning = context->IsRunning();

      if (sceneRunning) {
        Ref<ScriptInstance> scriptInstance = scriptEngine.GetEntityScriptInstance(
          selection.GetUUID(), sc.ScriptID);

        if (!scriptInstance) {
          ImGui::TreePop();
          ImGui::PopID();
          continue;
        }

        const auto &fields = scriptInstance->GetScriptClass()->GetFields();

        for (const auto &[_, field] : fields) {
          if (DrawRuntimeScriptComponents(field, scriptInstance, context))
            interacted = true;
        }
        if (!chosenAction.empty())
          scriptInstance->Invoke(chosenAction);
        if (scriptInstance->HasMethod("OnInspectorGUI")) {
          ImGui::PushID("OnInspectorGUI");
          scriptInstance->Invoke("OnInspectorGUI");
          EditorScripting::PopLeftoverIDs();
          ImGui::PopID();
        }
        ImGui::TreePop();
        ImGui::PopID();
        continue;
      }

      if (!scriptClassExists) {
        ImGui::TreePop();
        ImGui::PopID();
        continue;
      }

      Ref<ScriptClass> scriptClass = scriptEngine.GetScriptClass(sc.ClassName.c_str());
      const auto &fields = scriptClass->GetFields();

      auto &scriptFields = scriptEngine.GetScriptFieldMap(selection);
      auto &fieldInstanceMap = scriptFields[sc.ScriptID];

      bool edited = false;
      for (const auto &[fieldID, field] : fields) {
        if (DrawEditTimeScriptComponents(fieldID, field, context, selection, fieldInstanceMap))
          edited = true;
      }

      // Script code (OnInspectorGUI, a component menu action) runs on an edit-mode object holding
      // the values above; whatever it changes is written back like an inspector edit.
      const bool hasInspectorGUI = scriptEngine.ClassHasMethod(sc.ClassName, "OnInspectorGUI");
      if (hasInspectorGUI || !chosenAction.empty()) {
        if (Ref<ScriptInstance> editorInstance = scriptEngine.GetEditorInstance(selection, sc)) {
          if (!chosenAction.empty())
            editorInstance->GetScriptClass()->InvokeMethod<void>(chosenAction, editorInstance->GetManagedObject());
          if (hasInspectorGUI) {
            ImGui::Spacing();
            ImGui::PushID("OnInspectorGUI");
            editorInstance->Invoke("OnInspectorGUI");
            ImGui::PopID();
          }
          if (scriptEngine.PullEditorFields(selection, sc, editorInstance))
            edited = true;
        }
      }
      ImGui::TreePop();
      if (edited) {
        interacted = true;
        component.EditDirty = true;
        sc.EditDirty = true;
        if (PrefabManager::TracksOverrides(selection)) {
          component.PrefabDirty = true; // the container: GetDirtyComponents only looks at scripts if it's set
          sc.PrefabDirty = true;
        }
      }
    }
    ImGui::PopID();
  }

  for (auto it = scriptsToRemove.rbegin(); it != scriptsToRemove.rend(); ++it) {
    auto &osc = selection.GetComponent<ObjectStateComponent>();
    osc.DeletedComponents.push_back(component.Scripts[*it].ClassName);
    selection.RemoveScriptComponent(*it);
  }
  // The names in use, as the scripts now are (removed or changed ones no longer held).
  component.LoadedScriptNames.clear();
  for (const ScriptComponent &sc : component.Scripts)
    if (!sc.ClassName.empty() &&
        std::find(component.LoadedScriptNames.begin(), component.LoadedScriptNames.end(), sc.ClassName) ==
            component.LoadedScriptNames.end())
      component.LoadedScriptNames.push_back(sc.ClassName);
  // What the scripts require (a script just added or picked, say), added where it's missing.
  if (ScriptRequirements::Apply(selection))
    interacted = true;
  return interacted;
}

} // namespace CatEngine
