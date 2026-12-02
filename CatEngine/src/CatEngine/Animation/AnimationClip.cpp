#include "cepch.h" // IWYU pragma: keep

#include "AnimationClip.h"

#include "CatEngine/Core/Formatter.h"
#include "CatEngine/Project/Project.h"
#include "CatEngine/Scene/Components/Components.h"
#include "CatEngine/Scene/Entity.h"
#include "CatEngine/Scene/Scene.h"

#include <yaml-cpp/yaml.h>

namespace CatEngine {

// ---- Properties -------------------------------------------------------------------------------

const char *AnimPropertyName(AnimProperty p) {
  switch (p) {
    case AnimProperty::Position:         return "Position";
    case AnimProperty::Rotation:         return "Rotation";
    case AnimProperty::Scale:            return "Scale";
    case AnimProperty::Active:           return "Active";
    case AnimProperty::SpriteColor:      return "Sprite Color";
    case AnimProperty::SpriteRegion:     return "Sprite Frame";
    case AnimProperty::UIPosition:       return "UI Position";
    case AnimProperty::UISize:           return "UI Size";
    case AnimProperty::PanelColor:       return "Panel Color";
    case AnimProperty::TextColor:        return "Text Color";
    case AnimProperty::CanvasGroupAlpha: return "Canvas Group Alpha";
    default:                             return "?";
  }
}

int AnimPropertyComponents(AnimProperty p) {
  switch (p) {
    case AnimProperty::Position: case AnimProperty::Rotation: case AnimProperty::Scale: return 3;
    case AnimProperty::UIPosition: case AnimProperty::UISize: return 2;
    case AnimProperty::SpriteColor: case AnimProperty::PanelColor: case AnimProperty::TextColor: return 4;
    default: return 1;
  }
}

bool AnimPropertyIsDiscrete(AnimProperty p) { return p == AnimProperty::Active || p == AnimProperty::SpriteRegion; }

const char *AnimInterpolationName(AnimInterpolation i) {
  switch (i) {
    case AnimInterpolation::Linear:    return "Linear";
    case AnimInterpolation::Step:      return "Step";
    case AnimInterpolation::EaseIn:    return "Ease In";
    case AnimInterpolation::EaseOut:   return "Ease Out";
    case AnimInterpolation::EaseInOut: return "Ease In-Out";
  }
  return "?";
}

static float Ease(AnimInterpolation i, float t) {
  switch (i) {
    case AnimInterpolation::Step:      return 0.0f;
    case AnimInterpolation::EaseIn:    return t * t;
    case AnimInterpolation::EaseOut:   return 1.0f - (1.0f - t) * (1.0f - t);
    case AnimInterpolation::EaseInOut: return t * t * (3.0f - 2.0f * t);
    default:                           return t;
  }
}

// ---- Tracks and clips -------------------------------------------------------------------------

void AnimTrack::SortKeys() {
  std::stable_sort(Keys.begin(), Keys.end(), [](const AnimKey &a, const AnimKey &b) { return a.Time < b.Time; });
}

bool AnimTrack::Sample(float time, glm::vec4 &value, std::string &text) const {
  if (Keys.empty())
    return false;
  if (time <= Keys.front().Time || Keys.size() == 1) {
    value = Keys.front().Value;
    text = Keys.front().Text;
    return true;
  }
  if (time >= Keys.back().Time) {
    value = Keys.back().Value;
    text = Keys.back().Text;
    return true;
  }
  // The keys either side (binary search: clips can have many keys).
  const auto next = std::upper_bound(Keys.begin(), Keys.end(), time, [](float t, const AnimKey &k) { return t < k.Time; });
  const AnimKey &b = *next, &a = *(next - 1);
  const float span = b.Time - a.Time;
  const float t = span > 1e-6f ? (time - a.Time) / span : 1.0f;
  text = a.Text;
  if (AnimPropertyIsDiscrete(Property) || a.Interpolation == AnimInterpolation::Step) {
    value = a.Value;
    return true;
  }
  value = glm::mix(a.Value, b.Value, Ease(a.Interpolation, t));
  return true;
}

float AnimationClip::WrapTime(float time) const {
  if (Duration <= 1e-6f)
    return 0.0f;
  if (Loop)
    return std::fmod(std::max(time, 0.0f), Duration);
  return std::clamp(time, 0.0f, Duration);
}

AnimTrack *AnimationClip::FindTrack(const std::string &path, AnimProperty property) {
  for (AnimTrack &t : Tracks)
    if (t.Path == path && t.Property == property)
      return &t;
  return nullptr;
}

// ---- Files ------------------------------------------------------------------------------------

bool AnimationSerializer::Serialize(const std::filesystem::path &path, const AnimationClip &clip) {
  CE_PROFILE_FUNCTION();
  YAML::Emitter out;
  out << YAML::BeginMap;
  out << YAML::Key << "AnimationClip" << YAML::Value << YAML::BeginMap;
  out << YAML::Key << "Duration" << YAML::Value << clip.Duration;
  out << YAML::Key << "Loop" << YAML::Value << clip.Loop;
  out << YAML::Key << "Tracks" << YAML::Value << YAML::BeginSeq;
  for (const AnimTrack &t : clip.Tracks) {
    out << YAML::BeginMap;
    out << YAML::Key << "Path" << YAML::Value << t.Path;
    out << YAML::Key << "Property" << YAML::Value << (int)t.Property;
    out << YAML::Key << "Muted" << YAML::Value << t.Muted;
    out << YAML::Key << "Keys" << YAML::Value << YAML::BeginSeq;
    for (const AnimKey &k : t.Keys) {
      out << YAML::Flow << YAML::BeginMap;
      out << YAML::Key << "T" << YAML::Value << k.Time;
      out << YAML::Key << "V" << YAML::Value << k.Value;
      if (!k.Text.empty())
        out << YAML::Key << "S" << YAML::Value << k.Text;
      out << YAML::Key << "I" << YAML::Value << (int)k.Interpolation;
      out << YAML::EndMap;
    }
    out << YAML::EndSeq;
    out << YAML::EndMap;
  }
  out << YAML::EndSeq;
  out << YAML::EndMap << YAML::EndMap;
  std::ofstream file(path);
  if (!file)
    return false;
  file << out.c_str();
  return (bool)file;
}

bool AnimationSerializer::Deserialize(const std::filesystem::path &path, AnimationClip &clip) {
  CE_PROFILE_FUNCTION();
  YAML::Node root;
  try {
    root = YAML::LoadFile(path.string());
  } catch (const std::exception &e) {
    CE_API_ERROR("Animation '{}': {}", path.string(), e.what());
    return false;
  }
  const YAML::Node node = root["AnimationClip"];
  if (!node)
    return false;
  clip.Duration = std::max(node["Duration"].as<float>(1.0f), 0.01f);
  clip.Loop = node["Loop"].as<bool>(true);
  clip.Tracks.clear();
  for (const YAML::Node &tn : node["Tracks"]) {
    AnimTrack t;
    t.Path = tn["Path"].as<std::string>("");
    t.Property = (AnimProperty)std::clamp(tn["Property"].as<int>(0), 0, (int)AnimProperty::Count - 1);
    t.Muted = tn["Muted"].as<bool>(false);
    for (const YAML::Node &kn : tn["Keys"]) {
      AnimKey k;
      k.Time = std::max(kn["T"].as<float>(0.0f), 0.0f);
      k.Value = kn["V"].as<glm::vec4>(glm::vec4(0.0f));
      k.Text = kn["S"].as<std::string>("");
      k.Interpolation = (AnimInterpolation)std::clamp(kn["I"].as<int>(0), 0, 4);
      t.Keys.push_back(k);
    }
    t.SortKeys();
    clip.Tracks.push_back(std::move(t));
  }
  return true;
}

AssetHandle CreateNewAnimationClip(const std::filesystem::path &dir, const std::string &name) {
  CE_PROFILE_FUNCTION();
  std::filesystem::path path = dir / (name + ".catanim");
  for (int i = 1; std::filesystem::exists(path); ++i)
    path = dir / (name + "_" + std::to_string(i) + ".catanim");
  if (!AnimationSerializer::Serialize(path, AnimationClip()))
    return 0;
  return Project::GetActive()->GetEditorAssetManager()->ImportNewAsset(path);
}

// ---- Bindings ---------------------------------------------------------------------------------

Entity AnimBinding::Resolve(Entity root, const std::string &path) {
  if (!root || path.empty())
    return root;
  Scene *scene = root.GetScene();
  Entity current = root;
  size_t start = 0;
  while (current && start <= path.size()) {
    const size_t slash = path.find('/', start);
    const std::string name = path.substr(start, slash == std::string::npos ? std::string::npos : slash - start);
    Entity found;
    for (UUID child : current.GetComponent<RelationshipComponent>().Children)
      if (Entity c = scene->GetEntityByUUID(child); c && c.GetName() == name) {
        found = c;
        break;
      }
    current = found;
    if (slash == std::string::npos)
      break;
    start = slash + 1;
  }
  return current;
}

bool AnimBinding::PathOf(Entity root, Entity target, std::string &path) {
  path.clear();
  Scene *scene = root.GetScene();
  for (Entity e = target; e; ) {
    if (e == root)
      return true;
    path = path.empty() ? e.GetName() : e.GetName() + "/" + path;
    const UUID parent = e.GetComponent<RelationshipComponent>().Parent;
    e = parent ? scene->GetEntityByUUID(parent) : Entity{};
  }
  return false;
}

bool AnimBinding::Has(Entity e, AnimProperty p) {
  if (!e)
    return false;
  switch (p) {
    case AnimProperty::Position: case AnimProperty::Rotation: case AnimProperty::Scale: return e.HasComponent<TransformComponent>();
    case AnimProperty::Active: return true;
    case AnimProperty::SpriteColor: case AnimProperty::SpriteRegion: return e.HasComponent<SpriteRendererComponent>();
    case AnimProperty::UIPosition: case AnimProperty::UISize: return e.HasComponent<RectTransformComponent>();
    case AnimProperty::PanelColor: return e.HasComponent<PanelComponent>();
    case AnimProperty::TextColor: return e.HasComponent<TextComponent>();
    case AnimProperty::CanvasGroupAlpha: return e.HasComponent<CanvasGroupComponent>();
    default: return false;
  }
}

bool AnimBinding::Read(Entity e, AnimProperty p, glm::vec4 &v, std::string &text) {
  if (!Has(e, p))
    return false;
  v = glm::vec4(0.0f);
  text.clear();
  switch (p) {
    case AnimProperty::Position: v = glm::vec4(e.GetComponent<TransformComponent>().LocalPosition, 0.0f); break;
    case AnimProperty::Rotation: v = glm::vec4(glm::degrees(e.GetComponent<TransformComponent>().LocalRotation), 0.0f); break;
    case AnimProperty::Scale: v = glm::vec4(e.GetComponent<TransformComponent>().LocalScale, 0.0f); break;
    case AnimProperty::Active:
      v.x = !e.HasComponent<ObjectStateComponent>() || e.GetComponent<ObjectStateComponent>().SelfActive ? 1.0f : 0.0f;
      break;
    case AnimProperty::SpriteColor: v = e.GetComponent<SpriteRendererComponent>().Color; break;
    case AnimProperty::SpriteRegion: text = e.GetComponent<SpriteRendererComponent>().AtlasRegion; break;
    case AnimProperty::UIPosition: v = glm::vec4(e.GetComponent<RectTransformComponent>().Position, 0.0f, 0.0f); break;
    case AnimProperty::UISize: v = glm::vec4(e.GetComponent<RectTransformComponent>().Size, 0.0f, 0.0f); break;
    case AnimProperty::PanelColor: v = e.GetComponent<PanelComponent>().Color; break;
    case AnimProperty::TextColor: v = e.GetComponent<TextComponent>().Color; break;
    case AnimProperty::CanvasGroupAlpha: v.x = e.GetComponent<CanvasGroupComponent>().Alpha; break;
    default: return false;
  }
  return true;
}

void AnimBinding::Write(Entity e, AnimProperty p, const glm::vec4 &v, const std::string &text) {
  if (!Has(e, p))
    return;
  switch (p) {
    case AnimProperty::Position: e.GetComponent<TransformComponent>().LocalPosition = glm::vec3(v); break;
    case AnimProperty::Rotation: e.GetComponent<TransformComponent>().LocalRotation = glm::radians(glm::vec3(v)); break;
    case AnimProperty::Scale: e.GetComponent<TransformComponent>().LocalScale = glm::vec3(v); break;
    case AnimProperty::Active: {
      const bool on = v.x > 0.5f;
      const bool now = !e.HasComponent<ObjectStateComponent>() || e.GetComponent<ObjectStateComponent>().SelfActive;
      if (on != now)
        e.GetScene()->SetEntityActive(e, on);
      break;
    }
    case AnimProperty::SpriteColor: e.GetComponent<SpriteRendererComponent>().Color = v; break;
    case AnimProperty::SpriteRegion:
      if (!text.empty())
        e.GetComponent<SpriteRendererComponent>().AtlasRegion = text;
      break;
    case AnimProperty::UIPosition: e.GetComponent<RectTransformComponent>().Position = glm::vec2(v); break;
    case AnimProperty::UISize: e.GetComponent<RectTransformComponent>().Size = glm::max(glm::vec2(v), glm::vec2(0.0f)); break;
    case AnimProperty::PanelColor: e.GetComponent<PanelComponent>().Color = v; break;
    case AnimProperty::TextColor: e.GetComponent<TextComponent>().Color = v; break;
    case AnimProperty::CanvasGroupAlpha: e.GetComponent<CanvasGroupComponent>().Alpha = std::clamp(v.x, 0.0f, 1.0f); break;
    default: break;
  }
}

} // namespace CatEngine
