#include "cepch.h" // IWYU pragma: keep

#include "ScriptRequirements.h"

#include "CatEngine/Core/Hash.h"
#include "CatEngine/Prefab/PrefabManager.h"
#include "CatEngine/Scene/Scene.h"
#include "CatEngine/Scripting/ScriptEngine.h"

#include <cstring>
#include <functional>
#include <unordered_map>
#include <unordered_set>

namespace CatEngine::ScriptRequirements {

namespace {

struct ComponentOps {
  std::function<bool(Entity)> Has;
  std::function<void(Entity)> Add;
};

template <typename T> void Register(std::unordered_map<std::string, ComponentOps> &ops) {
  ops[ComponentName<T>()] = {[](Entity e) { return e.HasComponent<T>(); },
                             [](Entity e) {
                               T &component = e.AddComponent<T>();
                               if constexpr (requires { component.EditDirty; })
                                 component.EditDirty = true;
                               if constexpr (requires { component.PrefabDirty; })
                                 if (PrefabManager::TracksOverrides(e))
                                   component.PrefabDirty = true;
                             }};
}

template <typename... T> void RegisterAll(std::unordered_map<std::string, ComponentOps> &ops, ComponentGroup<T...>) {
  (Register<T>(ops), ...);
}

// Components by the name scripts use.
const std::unordered_map<std::string, ComponentOps> &Components() {
  static const std::unordered_map<std::string, ComponentOps> s_Ops = [] {
    std::unordered_map<std::string, ComponentOps> ops;
    RegisterAll(ops, AllComponents{});
    ops["Button"] = ops[ComponentName<ButtonVisualComponent>()]; // (scripts call it Button)
    return ops;
  }();
  return s_Ops;
}

const std::vector<std::string> &RequiredOf(const std::string &className) {
  static const std::vector<std::string> none;
  if (className.empty() || !ScriptEngine::Exists())
    return none;
  Ref<ScriptClass> scriptClass = ScriptEngine::GetMutable().GetScriptClass(className.c_str());
  return scriptClass ? scriptClass->GetRequired() : none;
}

bool HasScript(Entity entity, const std::string &className) {
  if (!entity.HasComponent<ScriptComponentContainer>())
    return false;
  for (const ScriptComponent &sc : entity.GetComponent<ScriptComponentContainer>().Scripts)
    if (sc.ClassName == className)
      return true;
  return false;
}

void AddScript(Entity entity, const std::string &className) {
  // (as the inspector adds one)
  ScriptComponent &sc = entity.AddScriptComponent();
  sc.ClassName = className;
  sc.ScriptID = Hash::GenerateFNVHash(className);
  sc.EditDirty = true;
  if (PrefabManager::TracksOverrides(entity))
    sc.PrefabDirty = true;
  auto &container = entity.GetComponent<ScriptComponentContainer>();
  container.LoadedScriptNames.push_back(className);
  container.EditDirty = true;
  if (PrefabManager::TracksOverrides(entity))
    container.PrefabDirty = true;
}

} // namespace

const std::string &ComponentName(const char *engineTypeName) {
  static std::unordered_map<std::string, std::string> s_Names;
  auto [it, added] = s_Names.try_emplace(engineTypeName ? engineTypeName : "");
  if (added) {
    std::string name = it->first;
    constexpr const char *kSuffix = "Component";
    if (name.size() > std::strlen(kSuffix) && name.compare(name.size() - std::strlen(kSuffix), std::string::npos, kSuffix) == 0)
      name.resize(name.size() - std::strlen(kSuffix));
    it->second = name;
  }
  return it->second;
}

bool Apply(Entity entity) {
  CE_PROFILE_FUNCTION();
  if (!entity || !entity.HasComponent<ScriptComponentContainer>() || !ScriptEngine::Exists())
    return false;
  bool addedAny = false;
  // Added scripts may require more: until nothing changes (bounded, against cycles).
  for (int pass = 0; pass < 8; ++pass) {
    std::vector<std::string> wanted;
    for (const ScriptComponent &sc : entity.GetComponent<ScriptComponentContainer>().Scripts)
      for (const std::string &name : RequiredOf(sc.ClassName))
        if (std::find(wanted.begin(), wanted.end(), name) == wanted.end())
          wanted.push_back(name);
    bool added = false;
    for (const std::string &name : wanted) {
      if (auto component = Components().find(name); component != Components().end()) {
        if (!component->second.Has(entity)) {
          component->second.Add(entity);
          added = true;
        }
      } else if (ScriptEngine::GetMutable().GetScriptClass(name.c_str())) {
        if (!HasScript(entity, name)) {
          AddScript(entity, name);
          added = true;
        }
      } else {
        static std::unordered_set<std::string> s_Warned; // (once per name)
        if (s_Warned.insert(name).second)
          CE_API_WARN("Required({}): no component or script is called that", name);
      }
    }
    if (!added)
      break;
    addedAny = true;
  }
  if (addedAny)
    entity.GetScene()->MarkDirty();
  return addedAny;
}

bool ApplyAll(Scene &scene) {
  CE_PROFILE_FUNCTION();
  if (scene.IsRunning())
    return false;
  bool addedAny = false;
  std::vector<Entity> entities;
  for (auto handle : scene.GetAllComponentsWith<ScriptComponentContainer>())
    entities.emplace_back(handle, &scene);
  for (Entity entity : entities)
    addedAny |= Apply(entity);
  return addedAny;
}

std::string RequiredBy(Entity entity, const std::string &name) {
  if (!entity || name.empty() || !entity.HasComponent<ScriptComponentContainer>())
    return {};
  for (const ScriptComponent &sc : entity.GetComponent<ScriptComponentContainer>().Scripts) {
    if (sc.ClassName == name)
      continue;
    const auto &required = RequiredOf(sc.ClassName);
    if (std::find(required.begin(), required.end(), name) != required.end())
      return sc.ClassName;
  }
  return {};
}

} // namespace CatEngine::ScriptRequirements
