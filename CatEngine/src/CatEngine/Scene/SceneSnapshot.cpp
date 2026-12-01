#include "cepch.h" // IWYU pragma: keep
#include "SceneSnapshot.h"

#include "Entity.h"
#include "Scene.h"
#include "SceneSerializer.h"
#include "UI/UIEventInvoker.h"

#include <yaml-cpp/yaml.h>

namespace CatEngine::SceneSnapshot {

namespace {

// Serializing normally clears every component's EditDirty marker; snapshots mustn't.
struct KeepEditFlags {
  bool Saved = SceneSerializer::s_ClearEditFlags;
  KeepEditFlags() { CE_PROFILE_FUNCTION(); SceneSerializer::s_ClearEditFlags = false; }
  ~KeepEditFlags() { CE_PROFILE_FUNCTION(); SceneSerializer::s_ClearEditFlags = Saved; }
};

std::string Emit(const YAML::Node &node) {
  CE_PROFILE_FUNCTION();
  YAML::Emitter out;
  out << node;
  return out.c_str();
}

} // namespace

std::string Capture(Entity e) {
  CE_PROFILE_FUNCTION();
  KeepEditFlags keep;
  YAML::Emitter out;
  SceneSerializer::SerializeEntity(out, e, /*includeChildren*/ false);
  return out.c_str();
}

void Restore(const Ref<Scene> &scene, const std::vector<std::pair<UUID, std::string>> &records) {
  CE_PROFILE_FUNCTION();
  // 1. Remove every named entity as it is now.
  for (const auto &[id, yaml] : records)
    scene->DestroyEntityRaw(id);

  // 2. Recreate the ones that should exist. Each starts as a root: its parent may be another
  //    entity still to be recreated, and creating under a missing parent would walk nothing.
  struct Links { UUID Id, Parent; std::vector<UUID> Children; };
  std::vector<Links> links;
  for (const auto &[id, yaml] : records) {
    if (yaml.empty())
      continue;
    try {
      YAML::Node node = YAML::Load(yaml);
      YAML::Node rel = node["RelationshipComponent"];
      const UUID parent = rel ? rel["ParentID"].as<uint64_t>(0) : 0;
      std::vector<UUID> children;
      if (rel && rel["Children"])
        for (const auto &child : rel["Children"])
          children.push_back(child.as<uint64_t>(0));
      if (rel)
        rel["Children"] = YAML::Node(YAML::NodeType::Sequence); // flat: nothing nested to create
      SceneSerializer::DeserializeEntity(node, 0, scene);
      links.push_back({id, parent, std::move(children)});
    } catch (const YAML::Exception &e) {
      CE_API_ERROR("Couldn't restore entity {}: {}", (uint64_t)id, e.what());
    }
  }

  // 3. Parents and child lists as they were, now that everything exists.
  std::vector<UUID> roots = scene->GetRootEntities();
  for (Links &l : links) {
    Entity e = scene->GetEntityByUUID(l.Id);
    if (!e)
      continue;
    auto &rc = e.GetComponent<RelationshipComponent>();
    rc.Parent = l.Parent;
    rc.Children = std::move(l.Children);
    if (l.Parent != 0)
      roots.erase(std::remove(roots.begin(), roots.end(), l.Id), roots.end());
  }
  scene->SetRootOrder(roots);
}

Entity CloneSubtree(const Ref<Scene> &scene, Entity source, UUID parent, const std::string &nameSuffix) {
  CE_PROFILE_FUNCTION();
  if (!source)
    return {};
  YAML::Node root;
  {
    KeepEditFlags keep;
    YAML::Emitter out;
    SceneSerializer::SerializeEntity(out, source, /*includeChildren*/ true);
    root = YAML::Load(out.c_str());
  }

  // Fresh IDs for the whole subtree, and every reference inside it rewritten.
  std::unordered_map<UUID, UUID> remap;
  std::function<void(const YAML::Node &)> collect = [&](const YAML::Node &n) {
    remap[n["Entity"].as<uint64_t>()] = UUID();
    if (auto rel = n["RelationshipComponent"])
      for (const auto &child : rel["Children"])
        collect(child);
  };
  collect(root);
  std::function<void(YAML::Node, UUID)> rewrite = [&](YAML::Node n, UUID newParent) {
    const UUID id = remap.at(n["Entity"].as<uint64_t>());
    n["Entity"] = (uint64_t)id;
    if (auto rel = n["RelationshipComponent"]) {
      rel["ParentID"] = (uint64_t)newParent;
      for (auto child : rel["Children"])
        rewrite(child, id);
    }
  };
  rewrite(root, parent);
  if (root["NameComponent"] && !nameSuffix.empty())
    root["NameComponent"]["Name"] = root["NameComponent"]["Name"].as<std::string>("") + nameSuffix;

  SceneSerializer::DeserializeEntity(root, parent, scene);

  // DeserializeEntity sets parents but not child lists: link the copy up in the same order.
  std::function<void(const YAML::Node &)> link = [&](const YAML::Node &n) {
    Entity e = scene->GetEntityByUUID(n["Entity"].as<uint64_t>());
    if (!e)
      return;
    std::vector<UUID> children;
    if (auto rel = n["RelationshipComponent"])
      for (const auto &child : rel["Children"]) {
        children.push_back(child["Entity"].as<uint64_t>());
        link(child);
      }
    e.GetComponent<RelationshipComponent>().Children = std::move(children);
  };
  link(root);

  Entity copy = scene->GetEntityByUUID(root["Entity"].as<uint64_t>());
  if (copy && parent != 0)
    if (Entity p = scene->GetEntityByUUID(parent))
      p.GetComponent<RelationshipComponent>().Children.push_back(copy.GetUUID());
  UIEvents::RemapTargets(copy, remap); // event targets / canvas cameras inside the copy
  return copy;
}

void PropagateEdits(const Ref<Scene> &scene, const std::string &before, const std::string &after,
                    const std::vector<UUID> &others) {
  CE_PROFILE_FUNCTION();
  if (before == after || others.empty())
    return;
  // Structure and identity are per entity; never copied across.
  static const std::set<std::string> kSkip = {"Entity", "NameComponent", "RelationshipComponent",
                                              "PrefabLinkComponent", "IDComponent"};
  YAML::Node a, b;
  try {
    a = YAML::Load(before);
    b = YAML::Load(after);
  } catch (const YAML::Exception &) {
    return;
  }

  // (component, field) pairs whose value changed on the edited entity.
  std::vector<std::pair<std::string, std::string>> changed;
  for (auto it : b) {
    const std::string comp = it.first.as<std::string>();
    if (kSkip.contains(comp) || !a[comp] || !it.second.IsMap())
      continue;
    if (Emit(a[comp]) == Emit(it.second))
      continue;
    for (auto field : it.second) {
      const std::string key = field.first.as<std::string>();
      if (key == "PrefabDirty")
        continue;
      if (!a[comp][key] || Emit(a[comp][key]) != Emit(field.second))
        changed.emplace_back(comp, key);
    }
  }
  if (changed.empty())
    return;

  std::vector<std::pair<UUID, std::string>> records;
  for (UUID id : others) {
    Entity e = scene->GetEntityByUUID(id);
    if (!e)
      continue;
    YAML::Node node = YAML::Load(Capture(e));
    bool touched = false;
    for (const auto &[comp, key] : changed) {
      if (!node[comp])
        continue; // doesn't have that component
      node[comp][key] = YAML::Clone(b[comp][key]);
      touched = true;
    }
    if (touched)
      records.emplace_back(id, Emit(node));
  }
  if (!records.empty())
    Restore(scene, records);
}

} // namespace CatEngine::SceneSnapshot
