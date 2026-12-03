#include "cepch.h" // IWYU pragma: keep

#include "DebugComponents.h"

#include "DrawComponents.h"

#include "CatEngine/AssetManager/AssetManager.h"
#include "CatEngine/Editor/ImGui/CEImGui.h"
#include "CatEngine/Project/Project.h"
#include "CatEngine/Renderer/Texture.h"
#include "CatEngine/Scripting/ScriptEngine.h"

#include "CatEngine/Physics/Physics.h"

#include <glm/gtc/quaternion.hpp>

#include <glm/gtc/constants.hpp>
#include <imgui.h>

namespace CatEngine {

namespace {

// ---- Formatting ----
std::string Fmt(const char *format, ...) {
  CE_PROFILE_FUNCTION();
  char buf[256];
  va_list args;
  va_start(args, format);
  std::vsnprintf(buf, sizeof(buf), format, args);
  va_end(args);
  return buf;
}
std::string Str(bool b) { CE_PROFILE_FUNCTION(); return b ? "true" : "false"; }
std::string Str(float f) { CE_PROFILE_FUNCTION(); return Fmt("%g", f); }
std::string Str(const glm::vec2 &v) { CE_PROFILE_FUNCTION(); return Fmt("(%g, %g)", v.x, v.y); }
std::string Str(const glm::vec3 &v) { CE_PROFILE_FUNCTION(); return Fmt("(%g, %g, %g)", v.x, v.y, v.z); }
std::string Str(const glm::vec4 &v) { CE_PROFILE_FUNCTION(); return Fmt("(%g, %g, %g, %g)", v.x, v.y, v.z, v.w); }
std::string Degrees(const glm::vec3 &radians) { CE_PROFILE_FUNCTION(); return Str(glm::degrees(radians)) + " deg"; }
std::string Ptr(const void *p) { CE_PROFILE_FUNCTION(); return p ? Fmt("%p", p) : "null"; }

// An asset handle with what it points at: "1234 (Name, Texture2D, loaded)".
std::string AssetLabel(AssetHandle handle) {
  CE_PROFILE_FUNCTION();
  if (!handle)
    return "0 (none)";
  std::string out = std::to_string((uint64_t)handle);
  auto project = Project::GetActive();
  auto manager = project ? project->GetEditorAssetManager() : nullptr;
  if (!manager || !manager->IsAssetHandleValid(handle))
    return out + " (missing)";
  const Asset::MetaData &meta = manager->GetMetaData(handle);
  return out + " (" + meta.AssetName + ", " + AssetTypeToString(meta.Type) +
         (manager->IsAssetLoaded(handle) ? ", loaded)" : ", not loaded)");
}

void Row(const std::string &label, const std::string &value) { CE_PROFILE_FUNCTION(); ImGuiDraw::StaticString(label, value); }

void Matrix(const std::string &label, const glm::mat4 &m) {
  CE_PROFILE_FUNCTION();
  // glm is column-major: print the rows as they read on paper.
  for (int r = 0; r < 4; ++r)
    Row(r == 0 ? label : "", Fmt("%.2f  %.2f  %.2f  %.2f", m[0][r], m[1][r], m[2][r], m[3][r]));
}

// Every component has some of these; shown at the end of its section.
template <typename T> void DirtyFlags(const T &c) {
  CE_PROFILE_FUNCTION();
  std::string flags;
  auto add = [&](const char *name, bool on) {
    if (on)
      flags += (flags.empty() ? "" : ", ") + std::string(name);
  };
  if constexpr (requires { c.RuntimeDirty; }) add("Runtime", c.RuntimeDirty);
  if constexpr (requires { c.EditDirty; }) add("Edit", c.EditDirty);
  if constexpr (requires { c.PrefabDirty; }) add("Prefab", c.PrefabDirty);
  Row("Dirty", flags.empty() ? "(clean)" : flags);
}
template <typename T> void ActiveFlag(const T &c) {
  CE_PROFILE_FUNCTION();
  if constexpr (requires { c.Active; })
    Row("Active", Str(c.Active));
}

// A framed, open-by-default section per component, styled like the editors' headers.
bool Section(const char *title) {
  CE_PROFILE_FUNCTION();
  ImGui::Spacing();
  const ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_Framed | ImGuiTreeNodeFlags_DefaultOpen |
                                   ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_FramePadding;
  return ImGui::TreeNodeEx(title, flags, "%s", title);
}

// A script field's value as text, from its bytes.
std::string FormatFieldValue(DataType type, const void *data, uint64_t size, const std::string &typeName) {
  CE_PROFILE_FUNCTION();
  if (!data)
    return "(unavailable)";
  switch (type) {
  case DataType::Bool: return Str(*(const bool *)data);
  case DataType::Short: return std::to_string(*(const int16_t *)data);
  case DataType::UShort: return std::to_string(*(const uint16_t *)data);
  case DataType::Int: return std::to_string(*(const int32_t *)data);
  case DataType::UInt: return std::to_string(*(const uint32_t *)data);
  case DataType::Long: return std::to_string(*(const int64_t *)data);
  case DataType::Float: return Str(*(const float *)data);
  case DataType::Double: return Fmt("%g", *(const double *)data);
  case DataType::Vector2: return Str(*(const glm::vec2 *)data);
  case DataType::Vector3: return Str(*(const glm::vec3 *)data);
  case DataType::Vector4: return Str(*(const glm::vec4 *)data);
  case DataType::String: return "\"" + *(const std::string *)data + "\"";
  case DataType::ScriptComponent:
    if (size == sizeof(void *))
      return Fmt("%p (%s)", *(void *const *)data, typeName.c_str());
    break;
  default:
    if (size == 8) // IDs: ULong, Entity, Texture, Prefab, component references
      return std::to_string(*(const uint64_t *)data);
    break;
  }
  return Fmt("(%s, %llu bytes)", typeName.c_str(), (unsigned long long)size);
}

// ---- Per component ----

void DebugTransform(Entity e) {
  CE_PROFILE_FUNCTION();
  const auto &tc = e.GetComponent<TransformComponent>();
  Row("Local Position", Str(tc.LocalPosition));
  Row("Local Rotation", Degrees(tc.LocalRotation));
  Row("Local Scale", Str(tc.LocalScale));
  Row("World Position (cached)", Str(tc.WorldPosition));
  Row("World Rotation (cached)", Degrees(tc.WorldRotation));
  Row("World Scale (cached)", Str(tc.WorldScale));
  Matrix("World Matrix", e.GetWorldTransform());
  DirtyFlags(tc);
}

void DebugRectTransform(Entity e, const Ref<Scene> &context) {
  CE_PROFILE_FUNCTION();
  const auto &rt = e.GetComponent<RectTransformComponent>();
  Row("Anchor Preset", std::to_string((int)rt.AnchorPreset));
  Row("Anchors (min / max)", Str(rt.AnchorMin) + " / " + Str(rt.AnchorMax));
  Row("Pivot", Str(rt.Pivot));
  Row("Position", Str(rt.Position));
  Row("Size", Str(rt.Size));
  if (const UIScreenRect *rect = context ? context->GetUIRect(e.GetUUID()) : nullptr) {
    Row("Laid-out Rect (min)", Str(rect->Min));
    Row("Laid-out Rect (max)", Str(rect->Max));
    Row("Laid-out Size", Str(rect->GetSize()));
  } else {
    Row("Laid-out Rect", "(not laid out)");
  }
  DirtyFlags(rt);
}

void DebugSprite(Entity e) {
  CE_PROFILE_FUNCTION();
  const auto &sr = e.GetComponent<SpriteRendererComponent>();
  ActiveFlag(sr);
  Row("Texture", AssetLabel(sr.Texture));
  if (sr.Texture && AssetManager::IsAssetHandleValid(sr.Texture) &&
      Project::GetActive()->GetEditorAssetManager()->IsAssetLoaded(sr.Texture))
    if (Ref<Texture2D> tex = AssetManager::GetAsset<Texture2D>(sr.Texture))
      Row("Texture Size / ID", Fmt("%u x %u / %u", tex->GetWidth(), tex->GetHeight(), tex->GetRendererID()));
  Row("Atlas", AssetLabel(sr.Atlas));
  Row("Atlas Region", sr.AtlasRegion.empty() ? "(none)" : sr.AtlasRegion);
  Row("Color", Str(sr.Color));
  Row("Tiling", Str(sr.TilingFactor));
  DirtyFlags(sr);
}

void DebugCircle(Entity e) {
  CE_PROFILE_FUNCTION();
  const auto &cr = e.GetComponent<CircleRendererComponent>();
  ActiveFlag(cr);
  Row("Color", Str(cr.Color));
  Row("Thickness / Fade", Str(cr.Thickness) + " / " + Str(cr.Fade));
  DirtyFlags(cr);
}

void DebugCamera(Entity e) {
  CE_PROFILE_FUNCTION();
  const auto &cc = e.GetComponent<CameraComponent>();
  const SceneCamera &cam = cc.Camera;
  ActiveFlag(cc);
  Row("Primary", Str(cc.Primary));
  const bool ortho = cam.GetProjectionType() == SceneCamera::ProjectionType::Orthographic;
  Row("Projection", ortho ? "Orthographic" : "Perspective");
  if (ortho) {
    Row("Ortho Size (applied)", Str(cam.GetOrthographicSize()));
    Row("Near / Far", Str(cam.GetOrthographicNearClip()) + " / " + Str(cam.GetOrthographicFarClip()));
  } else {
    Row("Vertical FOV", Str(glm::degrees(cam.GetPerspectiveVerticalFov())) + " deg");
    Row("Near / Far", Str(cam.GetPerspectiveNearClip()) + " / " + Str(cam.GetPerspectiveFarClip()));
  }
  Row("Aspect (applied)", Str(cam.GetAspectRatio()));
  static const char *modes[] = {"Match Viewport", "Ratio", "Pixels"};
  const int mode = (int)cc.AspectMode;
  Row("Aspect Mode", mode >= 0 && mode < 3 ? modes[mode] : "?");
  if (cc.AspectMode == CameraAspectMode::Pixels)
    Row("Integer Scaling / Stretch Fill", Str(cc.IntegerScaling) + " / " + Str(cc.StretchFill));
  // Where it would draw in a 1920x1080 output, as a reference for the letterboxing.
  const CameraViewInfo view = cc.Resolve(1920, 1080);
  Row("View in 1920x1080", Fmt("%dx%d at (%d, %d)", view.Size.x, view.Size.y, view.Origin.x, view.Origin.y));
  Matrix("Projection", cam.GetProjection());
  DirtyFlags(cc);
}

void DebugRigidbody(Entity e) {
  CE_PROFILE_FUNCTION();
  const auto &rb = e.GetComponent<Rigidbody2DComponent>();
  ActiveFlag(rb);
  static const char *types[] = {"Static", "Kinematic", "Dynamic"};
  Row("Type", types[std::clamp((int)rb.Type, 0, 2)]);
  Row("Fixed Rotation", Str(rb.FixedRotation));
  Row("Runtime Body", std::to_string(rb.RuntimeBody));
  CatPhysics::BodyState state;
  if (rb.RuntimeBody && Physics::Get().GetState(e, state)) {
    Row("Engine", Physics::Get().GetBackend(CatPhysics::Dimension::Two));
    Row("Body Position", Str(glm::vec2(state.Position.x, state.Position.y)));
    Row("Body Angle", Str(glm::degrees(glm::eulerAngles(glm::quat(state.Rotation.w, state.Rotation.x, state.Rotation.y, state.Rotation.z)).z)) + " deg");
    Row("Linear Velocity", Str(glm::vec2(state.LinearVelocity.x, state.LinearVelocity.y)));
    Row("Angular Velocity", Str(glm::degrees(state.AngularVelocity.z)) + " deg/s");
    Row("Awake", Str(state.Awake));
  } else {
    ImGui::TextDisabled("No physics body (created when Play or Simulate starts)");
  }
  DirtyFlags(rb);
}

void DebugBoxCollider(Entity e) {
  CE_PROFILE_FUNCTION();
  const auto &bc = e.GetComponent<BoxCollider2DComponent>();
  ActiveFlag(bc);
  Row("Offset / Size", Str(bc.Offset) + " / " + Str(bc.Size));
  Row("Rotation", Str(bc.Rotation));
  Row("Trigger / Density / Friction", Str(bc.IsTrigger) + " / " + Str(bc.Density) + " / " + Str(bc.Friction));
  DirtyFlags(bc);
}

void DebugCircleCollider(Entity e) {
  CE_PROFILE_FUNCTION();
  const auto &cc = e.GetComponent<CircleCollider2DComponent>();
  ActiveFlag(cc);
  Row("Offset / Radius", Str(cc.Offset) + " / " + Str(cc.Radius));
  Row("Trigger / Density / Friction", Str(cc.IsTrigger) + " / " + Str(cc.Density) + " / " + Str(cc.Friction));
  DirtyFlags(cc);
}

void DebugText(Entity e) {
  CE_PROFILE_FUNCTION();
  const auto &tc = e.GetComponent<TextComponent>();
  Row("Font", tc.Font ? AssetLabel(tc.Font) : "0 (default font)");
  Row("Characters", std::to_string(tc.Text.size()));
  Row("Font Size", tc.AutoSize ? Fmt("auto, %g..%g", tc.MinFontSize, tc.MaxFontSize) : Str(tc.FontSize));
  DirtyFlags(tc);
}

// The scripts: each one's state, then its fields as they are now (the running object in Play,
// the edit-time one otherwise), public and private.
void DebugScripts(Entity e, const Ref<Scene> &context) {
  CE_PROFILE_FUNCTION();
  ScriptEngine &engine = ScriptEngine::GetMutable();
  const bool running = context && context->IsRunning();
  for (const ScriptComponent &sc : e.GetComponent<ScriptComponentContainer>().Scripts) {
    ImGui::PushID((int)(uint64_t)sc.ScriptID);
    const std::string title = (sc.ClassName.empty() ? std::string("(no class)") : sc.ClassName) + "##Script";
    if (ImGui::TreeNodeEx(title.c_str(), ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_SpanAvailWidth)) {
      Row("Script ID", std::to_string((uint64_t)sc.ScriptID));
      ActiveFlag(sc);
      Row("Loaded", Str(sc.Loaded));
      Ref<ScriptClass> scriptClass = sc.ClassName.empty() ? nullptr : engine.GetScriptClass(sc.ClassName.c_str());
      if (!scriptClass) {
        ImGui::TextDisabled("Class not found in the compiled scripts");
      } else {
        Ref<ScriptInstance> instance = running ? engine.GetEntityScriptInstance(e.GetUUID(), sc.ScriptID)
                                               : engine.GetEditorInstance(e, sc);
        Row("Instance", instance ? (running ? "running" : "edit-time") : "(none)");
        auto value = [&](const std::string &name, DataType type, uint64_t size, const std::string &typeName,
                         bool isVector, uint64_t count) {
          if (isVector)
            return Fmt("(%s, %llu elements)", typeName.c_str(), (unsigned long long)count);
          return FormatFieldValue(type, instance ? instance->GetFieldPointer(name) : nullptr, size, typeName);
        };
        if (!scriptClass->GetFields().empty()) {
          ImGui::TextDisabled("Public");
          for (const auto &[id, field] : scriptClass->GetFields())
            Row(field.Name, value(field.Name, field.Type, field.Size, field.TypeName, field.IsVector, field.ElementCount));
        }
        ImGui::TextDisabled("Private / protected");
        if (scriptClass->GetDebugFields().empty())
          ImGui::TextDisabled("  (none)");
        for (const auto &field : scriptClass->GetDebugFields())
          Row(field.Name + (field.Protected ? " (protected)" : ""),
              value(field.Name, field.Type, field.Size, field.TypeName, false, 0));
      }
      DirtyFlags(sc);
      ImGui::TreePop();
    }
    ImGui::PopID();
  }
}

template <typename T> void DebugGeneric(Entity e) {
  CE_PROFILE_FUNCTION();
  const T &c = e.GetComponent<T>();
  ActiveFlag(c);
  DirtyFlags(c);
}

} // namespace

void DrawDebugComponents(Entity entity, const Ref<Scene> &context) {
  CE_PROFILE_FUNCTION();
  if (!entity)
    return;

  // Transform / RectTransform lead, as in the normal view.
  if (entity.HasComponent<RectTransformComponent>()) {
    if (Section("Rect Transform")) {
      DebugRectTransform(entity, context);
      ImGui::TreePop();
    }
  }
  if (entity.HasComponent<TransformComponent>() && Section("Transform")) {
    DebugTransform(entity);
    ImGui::TreePop();
  }

  for (const char *key : GetComponentKeysInOrder(entity)) {
    const std::string k = key;
    std::string title = k;
    if (k == "Scripts") title = "Scripts";
    else if (k == "EventSystem") title = "Event System";
    else if (k == "SpriteRenderer") title = "Sprite Renderer";
    else if (k == "CircleRenderer") title = "Circle Renderer";
    else if (k == "BoxCollider2D") title = "Box Collider 2D";
    else if (k == "CircleCollider2D") title = "Circle Collider 2D";
    else if (k == "Rigidbody2D") title = "Rigidbody 2D";
    else if (k == "CanvasGroup") title = "Canvas Group";

    ImGui::PushID(key);
    if (Section(title.c_str())) {
      if (k == "SpriteRenderer") DebugSprite(entity);
      else if (k == "CircleRenderer") DebugCircle(entity);
      else if (k == "Camera") DebugCamera(entity);
      else if (k == "Rigidbody2D") DebugRigidbody(entity);
      else if (k == "BoxCollider2D") DebugBoxCollider(entity);
      else if (k == "CircleCollider2D") DebugCircleCollider(entity);
      else if (k == "Scripts") DebugScripts(entity, context);
      else if (k == "Text") DebugText(entity);
      else if (k == "Canvas") DebugGeneric<CanvasComponent>(entity);
      else if (k == "CanvasGroup") DebugGeneric<CanvasGroupComponent>(entity);
      else if (k == "GridLayout") DebugGeneric<GridLayoutComponent>(entity);
      else if (k == "AudioSource") DebugGeneric<AudioSourceComponent>(entity);
      else if (k == "AudioListener") DebugGeneric<AudioListenerComponent>(entity);
      else if (k == "Animator") DebugGeneric<AnimatorComponent>(entity);
      else if (k == "NetworkObject") DebugGeneric<NetworkObjectComponent>(entity);
      else if (k == "Avatar") DebugGeneric<AvatarComponent>(entity);
      else if (k == "XRRig") DebugGeneric<XRRigComponent>(entity);
      else if (k == "XRGrabbable") DebugGeneric<XRGrabbableComponent>(entity);
      else if (k == "XRGrabAnchor") DebugGeneric<XRGrabAnchorComponent>(entity);
      else if (k == "XRLocomotion") DebugGeneric<XRLocomotionComponent>(entity);
      else if (k == "XRUIPointer") DebugGeneric<XRUIPointerComponent>(entity);
      else if (k == "XRHandModel") DebugGeneric<XRHandModelComponent>(entity);
      else if (k == "XRAvatar") DebugGeneric<XRAvatarComponent>(entity);
      else if (k == "Panel") DebugGeneric<PanelComponent>(entity);
      else if (k == "Slider") DebugGeneric<SliderComponent>(entity);
      else if (k == "Dropdown") DebugGeneric<DropdownComponent>(entity);
      else if (k == "InputText") DebugGeneric<InputTextComponent>(entity);
      else if (k == "Button") DebugGeneric<ButtonVisualComponent>(entity);
      else if (k == "Selectable") DebugGeneric<SelectableComponent>(entity);
      else if (k == "EventSystem") DebugGeneric<EventSystemComponent>(entity);
      ImGui::TreePop();
    }
    ImGui::PopID();
  }
}

} // namespace CatEngine
