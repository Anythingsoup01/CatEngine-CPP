#include "cepch.h" // IWYU pragma: keep

#include "AnimatorController.h"

#include "CatEngine/AssetManager/AssetManager.h"
#include "CatEngine/Core/Formatter.h"
#include "CatEngine/Project/Project.h"
#include "CatEngine/Scene/Entity.h"

#include <yaml-cpp/yaml.h>

namespace CatEngine {

const char *AnimConditionOpName(AnimConditionOp op) {
  switch (op) {
    case AnimConditionOp::Greater:   return ">";
    case AnimConditionOp::Less:      return "<";
    case AnimConditionOp::Equals:    return "==";
    case AnimConditionOp::NotEquals: return "!=";
    case AnimConditionOp::IsTrue:    return "is true";
    case AnimConditionOp::IsFalse:   return "is false";
  }
  return "?";
}

int AnimatorController::FindState(const std::string &name) const {
  for (int i = 0; i < (int)States.size(); ++i)
    if (States[i].Name == name)
      return i;
  return -1;
}

const AnimParam *AnimatorController::FindParam(const std::string &name) const {
  for (const AnimParam &p : Params)
    if (p.Name == name)
      return &p;
  return nullptr;
}

void AnimatorController::RemoveState(int index) {
  if (index < 0 || index >= (int)States.size())
    return;
  States.erase(States.begin() + index);
  std::erase_if(Transitions, [&](const AnimTransition &t) { return t.From == index || t.To == index; });
  for (AnimTransition &t : Transitions) {
    if (t.From > index)
      --t.From;
    if (t.To > index)
      --t.To;
  }
  if (DefaultState == index)
    DefaultState = 0;
  else if (DefaultState > index)
    --DefaultState;
}

// ---- Files ------------------------------------------------------------------------------------

bool AnimatorSerializer::Serialize(const std::filesystem::path &path, const AnimatorController &c) {
  CE_PROFILE_FUNCTION();
  YAML::Emitter out;
  out << YAML::BeginMap << YAML::Key << "AnimatorController" << YAML::Value << YAML::BeginMap;
  out << YAML::Key << "DefaultState" << YAML::Value << c.DefaultState;
  out << YAML::Key << "AnyStatePosition" << YAML::Value << c.AnyStatePosition;
  out << YAML::Key << "EntryPosition" << YAML::Value << c.EntryPosition;
  out << YAML::Key << "Parameters" << YAML::Value << YAML::BeginSeq;
  for (const AnimParam &p : c.Params)
    out << YAML::Flow << YAML::BeginMap << YAML::Key << "Name" << YAML::Value << p.Name << YAML::Key << "Type" << YAML::Value
        << (int)p.Type << YAML::Key << "Default" << YAML::Value << p.Default << YAML::EndMap;
  out << YAML::EndSeq;
  out << YAML::Key << "States" << YAML::Value << YAML::BeginSeq;
  for (const AnimState &s : c.States)
    out << YAML::Flow << YAML::BeginMap << YAML::Key << "Name" << YAML::Value << s.Name << YAML::Key << "Clip" << YAML::Value
        << s.Clip << YAML::Key << "Speed" << YAML::Value << s.Speed << YAML::Key << "Position" << YAML::Value << s.Position
        << YAML::EndMap;
  out << YAML::EndSeq;
  out << YAML::Key << "Transitions" << YAML::Value << YAML::BeginSeq;
  for (const AnimTransition &t : c.Transitions) {
    out << YAML::BeginMap;
    out << YAML::Key << "From" << YAML::Value << t.From;
    out << YAML::Key << "To" << YAML::Value << t.To;
    out << YAML::Key << "HasExitTime" << YAML::Value << t.HasExitTime;
    out << YAML::Key << "ExitTime" << YAML::Value << t.ExitTime;
    out << YAML::Key << "Duration" << YAML::Value << t.Duration;
    out << YAML::Key << "Conditions" << YAML::Value << YAML::BeginSeq;
    for (const AnimCondition &cond : t.Conditions)
      out << YAML::Flow << YAML::BeginMap << YAML::Key << "Param" << YAML::Value << cond.Param << YAML::Key << "Op"
          << YAML::Value << (int)cond.Op << YAML::Key << "Threshold" << YAML::Value << cond.Threshold << YAML::EndMap;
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

bool AnimatorSerializer::Deserialize(const std::filesystem::path &path, AnimatorController &c) {
  CE_PROFILE_FUNCTION();
  YAML::Node root;
  try {
    root = YAML::LoadFile(path.string());
  } catch (const std::exception &e) {
    CE_API_ERROR("Animator '{}': {}", path.string(), e.what());
    return false;
  }
  const YAML::Node node = root["AnimatorController"];
  if (!node)
    return false;
  c.Params.clear();
  for (const YAML::Node &n : node["Parameters"])
    c.Params.push_back({n["Name"].as<std::string>("Param"), (AnimParamType)std::clamp(n["Type"].as<int>(0), 0, 3), n["Default"].as<float>(0.0f)});
  c.States.clear();
  for (const YAML::Node &n : node["States"])
    c.States.push_back({n["Name"].as<std::string>("State"), n["Clip"].as<AssetHandle>(AssetHandle(0)), n["Speed"].as<float>(1.0f),
                        n["Position"].as<glm::vec2>(glm::vec2(0.0f))});
  const int count = (int)c.States.size();
  c.Transitions.clear();
  for (const YAML::Node &n : node["Transitions"]) {
    AnimTransition t;
    t.From = n["From"].as<int>(0);
    t.To = n["To"].as<int>(0);
    if ((t.From != AnimTransition::kAnyState && (t.From < 0 || t.From >= count)) || t.To < 0 || t.To >= count)
      continue;
    t.HasExitTime = n["HasExitTime"].as<bool>(false);
    t.ExitTime = std::max(n["ExitTime"].as<float>(1.0f), 0.0f);
    t.Duration = std::max(n["Duration"].as<float>(0.15f), 0.0f);
    for (const YAML::Node &cn : n["Conditions"])
      t.Conditions.push_back({cn["Param"].as<std::string>(""), (AnimConditionOp)std::clamp(cn["Op"].as<int>(0), 0, 5),
                              cn["Threshold"].as<float>(0.0f)});
    c.Transitions.push_back(std::move(t));
  }
  c.DefaultState = std::clamp(node["DefaultState"].as<int>(0), 0, std::max(count - 1, 0));
  c.AnyStatePosition = node["AnyStatePosition"].as<glm::vec2>(c.AnyStatePosition);
  c.EntryPosition = node["EntryPosition"].as<glm::vec2>(c.EntryPosition);
  return true;
}

AssetHandle CreateNewAnimatorController(const std::filesystem::path &dir, const std::string &name) {
  CE_PROFILE_FUNCTION();
  std::filesystem::path path = dir / (name + ".catanimator");
  for (int i = 1; std::filesystem::exists(path); ++i)
    path = dir / (name + "_" + std::to_string(i) + ".catanimator");
  AnimatorController controller;
  controller.States.push_back({"Idle", 0, 1.0f, {0.0f, 0.0f}});
  if (!AnimatorSerializer::Serialize(path, controller))
    return 0;
  return Project::GetActive()->GetEditorAssetManager()->ImportNewAsset(path);
}

// ---- Playback ---------------------------------------------------------------------------------

static Ref<AnimationClip> ClipOf(const AnimatorController &c, int state) {
  if (state < 0 || state >= (int)c.States.size())
    return nullptr;
  const AssetHandle h = c.States[state].Clip;
  if (h == 0 || !AssetManager::IsAssetHandleValid(h) || AssetManager::GetAssetType(h) != AssetType::AnimationClip)
    return nullptr;
  return AssetManager::GetAsset<AnimationClip>(h);
}

void AnimatorPlayback::Reset(const AnimatorController &c) {
  State = c.States.empty() ? -1 : std::clamp(c.DefaultState, 0, (int)c.States.size() - 1);
  Time = NextTime = Blend = BlendDuration = 0.0f;
  Next = -1;
  Triggers.clear();
  for (const AnimParam &p : c.Params)
    Values.try_emplace(p.Name, p.Type == AnimParamType::Trigger ? 0.0f : p.Default); // (values set before the first frame stay)
}

float AnimatorPlayback::Normalized(const AnimatorController &c, int state, float time) const {
  Ref<AnimationClip> clip = ClipOf(c, state);
  return clip && clip->Duration > 1e-6f ? time / clip->Duration : 1.0f;
}

bool AnimatorPlayback::Holds(const AnimatorController &c, const AnimCondition &cond) const {
  const AnimParam *param = c.FindParam(cond.Param);
  if (!param)
    return false;
  if (param->Type == AnimParamType::Trigger)
    return Triggers.contains(cond.Param);
  const auto it = Values.find(cond.Param);
  const float v = it != Values.end() ? it->second : param->Default;
  switch (cond.Op) {
    case AnimConditionOp::Greater:   return v > cond.Threshold;
    case AnimConditionOp::Less:      return v < cond.Threshold;
    case AnimConditionOp::Equals:    return std::abs(v - cond.Threshold) < 1e-4f;
    case AnimConditionOp::NotEquals: return std::abs(v - cond.Threshold) >= 1e-4f;
    case AnimConditionOp::IsTrue:    return v > 0.5f;
    case AnimConditionOp::IsFalse:   return v <= 0.5f;
  }
  return false;
}

void AnimatorPlayback::Advance(const AnimatorController &c, float dt) {
  if (c.States.empty())
    return;
  if (State < 0 || State >= (int)c.States.size())
    Reset(c);

  // A transition, if one is due (Any State's first), and none is underway.
  if (Next < 0) {
    auto due = [&](const AnimTransition &t) {
      if (t.To == State && t.From == AnimTransition::kAnyState)
        return false; // (Any State back into what's already playing would restart it every frame)
      if (t.HasExitTime && Normalized(c, State, Time) < t.ExitTime)
        return false;
      if (!t.HasExitTime && t.Conditions.empty())
        return false; // (nothing would ever stop it firing)
      for (const AnimCondition &cond : t.Conditions)
        if (!Holds(c, cond))
          return false;
      return true;
    };
    const AnimTransition *chosen = nullptr;
    for (int pass = 0; pass < 2 && !chosen; ++pass)
      for (const AnimTransition &t : c.Transitions)
        if ((pass == 0 ? t.From == AnimTransition::kAnyState : t.From == State) && due(t)) {
          chosen = &t;
          break;
        }
    if (chosen) {
      for (const AnimCondition &cond : chosen->Conditions) // (a trigger is used up by the transition it fires)
        Triggers.erase(cond.Param);
      Next = chosen->To;
      NextTime = 0.0f;
      Blend = 0.0f;
      BlendDuration = chosen->Duration;
    }
  }

  Time += dt * c.States[State].Speed;
  if (Next >= 0) {
    NextTime += dt * c.States[Next].Speed;
    Blend += dt;
    if (Blend >= BlendDuration) {
      State = Next;
      Time = NextTime;
      Next = -1;
    }
  }
}

void AnimatorPlayback::Apply(const AnimatorController &c, Entity root) const {
  if (!root)
    return;
  struct Value {
    glm::vec4 V{0.0f};
    std::string Text;
    bool Discrete = false;
  };
  auto sample = [&](int state, float time, std::unordered_map<std::string, std::pair<const AnimTrack *, Value>> &out) {
    Ref<AnimationClip> clip = ClipOf(c, state);
    if (!clip)
      return;
    const float t = clip->WrapTime(time);
    for (const AnimTrack &track : clip->Tracks) {
      if (track.Muted)
        continue;
      Value v;
      v.Discrete = AnimPropertyIsDiscrete(track.Property);
      if (track.Sample(t, v.V, v.Text))
        out[track.Path + "|" + std::to_string((int)track.Property)] = {&track, v};
    }
  };
  std::unordered_map<std::string, std::pair<const AnimTrack *, Value>> from, to;
  sample(State, Time, from);
  if (Next >= 0) {
    sample(Next, NextTime, to);
    const float w = BlendDuration > 1e-6f ? std::clamp(Blend / BlendDuration, 0.0f, 1.0f) : 1.0f;
    for (auto &[key, entry] : to) {
      auto it = from.find(key);
      if (it == from.end()) {
        from[key] = entry;
        continue;
      }
      Value &a = it->second.second;
      const Value &b = entry.second;
      if (a.Discrete) {
        if (w >= 0.5f)
          a = b;
      } else {
        a.V = glm::mix(a.V, b.V, w);
      }
    }
  }
  for (const auto &[key, entry] : from)
    if (Entity target = AnimBinding::Resolve(root, entry.first->Path))
      AnimBinding::Write(target, entry.first->Property, entry.second.V, entry.second.Text);
}

} // namespace CatEngine
