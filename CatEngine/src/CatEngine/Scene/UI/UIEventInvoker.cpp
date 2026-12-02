#include "cepch.h" // IWYU pragma: keep
#include "UIEventInvoker.h"

#include "CatEngine/Scene/Components/Components.h" // IWYU pragma: keep
#include "CatEngine/Scene/Entity.h"
#include "CatEngine/Scene/Scene.h"
#include "CatEngine/Scripting/ScriptEngine.h"

namespace CatEngine::UIEvents {

namespace {

// Builds a property whose value is a plain field of component C.
template <typename C, typename F>
UIProperty Field(const char *id, const char *component, const char *name, UIArgType type, F C::*field) {
  CE_PROFILE_FUNCTION();
  UIProperty p{id, component, name, type, nullptr, nullptr, nullptr};
  p.Has = [](Entity e) { return e.HasComponent<C>(); };
  p.Set = [field, type](Entity e, const UIArgument &a) {
    auto &v = e.GetComponent<C>().*field;
    if constexpr (std::is_same_v<F, bool>) v = a.Bool;
    else if constexpr (std::is_same_v<F, int32_t>) v = a.Int;
    else if constexpr (std::is_same_v<F, float>) v = a.Float;
    else if constexpr (std::is_same_v<F, std::string>) v = a.String;
    else if constexpr (std::is_same_v<F, glm::vec2>) v = glm::vec2(a.Vec);
    else if constexpr (std::is_same_v<F, glm::vec3>) v = glm::vec3(a.Vec);
    else if constexpr (std::is_same_v<F, glm::vec4>) v = a.Vec;
    // Fields marked dirty here are runtime changes; nothing in the editor needs to know.
  };
  p.Get = [field, type](Entity e, UIArgument &a) {
    const auto &v = e.GetComponent<C>().*field;
    a.Type = type;
    if constexpr (std::is_same_v<F, bool>) a.Bool = v;
    else if constexpr (std::is_same_v<F, int32_t>) a.Int = v;
    else if constexpr (std::is_same_v<F, float>) a.Float = v;
    else if constexpr (std::is_same_v<F, std::string>) a.String = v;
    else if constexpr (std::is_same_v<F, glm::vec2>) a.Vec = glm::vec4(v, 0.0f, 0.0f);
    else if constexpr (std::is_same_v<F, glm::vec3>) a.Vec = glm::vec4(v, 0.0f);
    else if constexpr (std::is_same_v<F, glm::vec4>) a.Vec = v;
  };
  return p;
}

std::vector<UIProperty> BuildProperties() {
  CE_PROFILE_FUNCTION();
  using T = UIArgType;
  std::vector<UIProperty> p;

  // Object state. Active goes through the scene so children update with it.
  {
    UIProperty active{"ObjectState.Active", "Object", "Active", T::Bool, nullptr, nullptr, nullptr};
    active.Has = [](Entity e) { return e.HasComponent<ObjectStateComponent>(); };
    active.Set = [](Entity e, const UIArgument &a) { e.GetScene()->SetEntityActive(e, a.Bool); };
    active.Get = [](Entity e, UIArgument &a) {
      a.Type = T::Bool;
      a.Bool = e.GetComponent<ObjectStateComponent>().SelfActive;
    };
    p.push_back(std::move(active));
  }
  p.push_back(Field("Name.Name", "Object", "Name", T::String, &NameComponent::Name));
  p.push_back(Field("Tag.Tag", "Object", "Tag", T::String, &TagComponent::Tag));
  p.push_back(Field("Layer.Layer", "Object", "Layer", T::String, &LayerComponent::Layer));

  p.push_back(Field("Transform.Position", "Transform", "Position", T::Vec3, &TransformComponent::LocalPosition));
  p.push_back(Field("Transform.Rotation", "Transform", "Rotation", T::Vec3, &TransformComponent::LocalRotation));
  p.push_back(Field("Transform.Scale", "Transform", "Scale", T::Vec3, &TransformComponent::LocalScale));

  p.push_back(Field("RectTransform.Position", "Rect Transform", "Position", T::Vec2, &RectTransformComponent::Position));
  p.push_back(Field("RectTransform.Size", "Rect Transform", "Size", T::Vec2, &RectTransformComponent::Size));

  p.push_back(Field("SpriteRenderer.Color", "Sprite Renderer", "Color", T::Color, &SpriteRendererComponent::Color));
  p.push_back(Field("SpriteRenderer.Tiling", "Sprite Renderer", "Tiling", T::Float, &SpriteRendererComponent::TilingFactor));
  p.push_back(Field("CircleRenderer.Color", "Circle Renderer", "Color", T::Color, &CircleRendererComponent::Color));

  p.push_back(Field("Panel.Color", "Panel", "Color", T::Color, &PanelComponent::Color));
  p.push_back(Field("Panel.RaycastTarget", "Panel", "Raycast Target", T::Bool, &PanelComponent::RaycastTarget));
  p.push_back(Field("Button.Color", "Button", "Normal Color", T::Color, &ButtonVisualComponent::NormalColor));
  p.push_back(Field("Button.RaycastTarget", "Button", "Raycast Target", T::Bool, &ButtonVisualComponent::RaycastTarget));

  p.push_back(Field("Text.Text", "Text", "Text", T::String, &TextComponent::Text));
  p.push_back(Field("InputText.Text", "Input Text", "Text", T::String, &InputTextComponent::Text));
  p.push_back(Field("InputText.Placeholder", "Input Text", "Placeholder", T::String, &InputTextComponent::Placeholder));
  p.push_back(Field("Text.FontSize", "Text", "Font Size", T::Float, &TextComponent::FontSize));
  p.push_back(Field("Text.AutoSize", "Text", "Auto Size", T::Bool, &TextComponent::AutoSize));
  p.push_back(Field("Text.Color", "Text", "Color", T::Color, &TextComponent::Color));

  p.push_back(Field("Selectable.Interactable", "Selectable", "Interactable", T::Bool, &SelectableComponent::Interactable));

  p.push_back(Field("CanvasGroup.Alpha", "Canvas Group", "Alpha", T::Float, &CanvasGroupComponent::Alpha));
  p.push_back(Field("CanvasGroup.Interactable", "Canvas Group", "Interactable", T::Bool, &CanvasGroupComponent::Interactable));
  p.push_back(Field("CanvasGroup.BlocksRaycasts", "Canvas Group", "Blocks Raycasts", T::Bool, &CanvasGroupComponent::BlocksRaycasts));

  // Slider/Dropdown values are sanitized the same way user input is.
  {
    UIProperty v = Field("Slider.Value", "Slider", "Value", T::Float, &SliderComponent::Value);
    v.Set = [](Entity e, const UIArgument &a) {
      auto &s = e.GetComponent<SliderComponent>();
      s.Value = s.Sanitize(a.Float);
    };
    p.push_back(std::move(v));
  }
  p.push_back(Field("Slider.MinValue", "Slider", "Min Value", T::Float, &SliderComponent::MinValue));
  p.push_back(Field("Slider.MaxValue", "Slider", "Max Value", T::Float, &SliderComponent::MaxValue));
  {
    UIProperty v = Field("Dropdown.Value", "Dropdown", "Value", T::Int, &DropdownComponent::Value);
    v.Set = [](Entity e, const UIArgument &a) {
      auto &d = e.GetComponent<DropdownComponent>();
      if (a.Int >= 0 && a.Int < (int32_t)d.Options.size())
        d.Value = a.Int;
    };
    p.push_back(std::move(v));
  }
  return p;
}

} // namespace

const std::vector<UIProperty> &Properties() {
  CE_PROFILE_FUNCTION();
  static const std::vector<UIProperty> s_Properties = BuildProperties();
  return s_Properties;
}

const UIProperty *FindProperty(std::string_view id) {
  CE_PROFILE_FUNCTION();
  for (const UIProperty &p : Properties())
    if (id == p.Id)
      return &p;
  return nullptr;
}

Entity ResolveTarget(Entity owner, const UIPersistentCall &call) {
  CE_PROFILE_FUNCTION();
  if (call.Target == 0)
    return owner;
  return owner.GetScene() ? owner.GetScene()->GetEntityByUUID(call.Target) : Entity{};
}

void Invoke(Entity owner, const UIEventList &list, const UIArgument *value) {
  CE_PROFILE_FUNCTION();
  if (list.Calls.empty() || !owner)
    return;
  // Copied: a call may change the owner's components (even this list), and the loop must not
  // read through a reference that a change just invalidated.
  const std::vector<UIPersistentCall> calls = list.Calls;
  for (const UIPersistentCall &call : calls) {
    if (!call.Enabled || call.Member.empty())
      continue;
    Entity target = ResolveTarget(owner, call);
    if (!target) {
      CE_API_WARN("UI event on '{}': {}'s target ({}) isn't in the scene; call skipped", owner.GetName(), call.Member,
                  (uint64_t)call.Target);
      continue;
    }
    const UIArgument &argument = call.Dynamic && value && value->Type == call.Argument.Type ? *value : call.Argument;

    if (call.Kind == UICallKind::SetProperty) {
      const UIProperty *prop = FindProperty(call.Member);
      if (prop && prop->Has(target))
        prop->Set(target, argument);
    } else {
      const size_t dot = call.Member.find('.');
      if (dot == std::string::npos)
        continue;
      ScriptEngine::GetMutable().InvokeUICall(target, call.Member.substr(0, dot), call.Member.substr(dot + 1),
                                              argument);
    }
  }
}

std::string DescribeMember(const UIPersistentCall &call) {
  CE_PROFILE_FUNCTION();
  if (call.Member.empty())
    return "No Function";
  if (call.Kind == UICallKind::SetProperty) {
    const UIProperty *prop = FindProperty(call.Member);
    return prop ? std::string(prop->Component) + "." + prop->Name : call.Member + " (missing)";
  }
  return call.Member + "()";
}

void BuildHierarchyMap(Entity from, Entity to, std::unordered_map<UUID, UUID> &map) {
  CE_PROFILE_FUNCTION();
  if (!from || !to)
    return;
  map[from.GetUUID()] = to.GetUUID();

  Scene *fromScene = from.GetScene();
  Scene *toScene = to.GetScene();
  std::vector<UUID> unmatched = to.GetComponent<RelationshipComponent>().Children;
  for (UUID childID : from.GetComponent<RelationshipComponent>().Children) {
    Entity child = fromScene->GetEntityByUUID(childID);
    if (!child)
      continue;
    for (auto it = unmatched.begin(); it != unmatched.end(); ++it) {
      Entity candidate = toScene->GetEntityByUUID(*it);
      if (candidate && candidate.GetName() == child.GetName()) {
        unmatched.erase(it);
        BuildHierarchyMap(child, candidate, map);
        break;
      }
    }
  }
}

void RemapTargets(Entity root, const std::unordered_map<UUID, UUID> &map) {
  CE_PROFILE_FUNCTION();
  if (!root)
    return;
  if (root.HasComponent<ButtonVisualComponent>()) {
    for (UIEventList &list : root.GetComponent<ButtonVisualComponent>().Events)
      for (UIPersistentCall &call : list.Calls)
        if (auto it = map.find(call.Target); call.Target != 0 && it != map.end())
          call.Target = it->second;
  }
  if (root.HasComponent<InputTextComponent>()) {
    for (UIEventList &list : root.GetComponent<InputTextComponent>().Events)
      for (UIPersistentCall &call : list.Calls)
        if (auto it = map.find(call.Target); call.Target != 0 && it != map.end())
          call.Target = it->second;
  }
  if (root.HasComponent<CanvasComponent>()) {
    UUID &camera = root.GetComponent<CanvasComponent>().RenderCamera;
    if (auto it = map.find(camera); camera != 0 && it != map.end())
      camera = it->second;
  }
  const std::vector<UUID> children = root.GetComponent<RelationshipComponent>().Children;
  for (UUID id : children)
    RemapTargets(root.GetScene()->GetEntityByUUID(id), map);
}

} // namespace CatEngine::UIEvents
