#include "cepch.h" // IWYU pragma: keep
#include "PrefabManager.h"

#include "CatEngine/Scene/UI/UIEventInvoker.h"

#include "PrefabSerializer.h"

#include "CatEngine/AssetManager/AssetManager.h"
#include "CatEngine/Project/Project.h"
#include "CatEngine/Scene/Entity.h"
#include "CatEngine/Scripting/ScriptEngine.h"
#include "CatEngine/Scene/SceneSnapshot.h"

#include <yaml-cpp/yaml.h>

#include <map>
#include <sstream>

namespace CatEngine {

namespace PrefabUtil {
template <typename... Component>
static void CopyComponentIfExists(Entity dst, Entity src) {
  CE_PROFILE_FUNCTION();
  (
    [&]() {
      if (src.HasComponent<Component>())
        dst.AddOrReplaceComponent<Component>(src.GetComponent<Component>());
    }(),
    ...);
}

template <typename... Component>
static void CopyComponentIfExists(ComponentGroup<Component...>, Entity dst,
                                  Entity src) {
  CE_PROFILE_FUNCTION();
  CopyComponentIfExists<Component...>(dst, src);
}

template <typename T>
static void CopyComponentIfExistsForEntity(entt::registry &dstRegistry,
                                           entt::registry &srcRegistry,
                                           entt::entity srcEntity,
                                           entt::entity destEntity) {
  CE_PROFILE_FUNCTION();
  if (srcRegistry.any_of<T>(srcEntity)) {
    auto &srcComponent = srcRegistry.get<T>(srcEntity);
    dstRegistry.emplace_or_replace<T>(destEntity, srcComponent);
  }
}


using PrefabComponents = ComponentGroup<
    TagComponent,
    LayerComponent,
    ObjectStateComponent,
    TransformComponent,
    CameraComponent,
    SpriteRendererComponent,
    CircleRendererComponent,
    MeshRendererComponent,
    DirectionalLightComponent,
    PointLightComponent, SpotLightComponent,
    Rigidbody2DComponent,
    BoxCollider2DComponent,
    CircleCollider2DComponent,
    Rigidbody3DComponent,
    BoxCollider3DComponent,
    SphereCollider3DComponent,
    CapsuleCollider3DComponent,
    MeshCollider3DComponent,
    ScriptComponentContainer,
    RectTransformComponent,
    CanvasComponent,
    CanvasGroupComponent,
    GridLayoutComponent,
    AudioSourceComponent,
    AudioListenerComponent,
    AnimatorComponent,
    NetworkObjectComponent,
    AvatarComponent,
    XRRigComponent,
    XRGrabbableComponent,
    XRGrabAnchorComponent,
    XRLocomotionComponent,
    XRUIPointerComponent,
    XRHandModelComponent,
    XRAvatarComponent,
    PanelComponent,
    TextComponent,
    SliderComponent,
    DropdownComponent,
    InputTextComponent,
    ButtonVisualComponent,
    SelectableComponent,
    EventSystemComponent>;

template <typename T>
static void AddIfDirty(Entity e, std::vector<std::string> &out, const char *label) {
  CE_PROFILE_FUNCTION();
  if (e.HasComponent<T>() && e.GetComponent<T>().PrefabDirty)
    out.push_back(label);
}

template <typename... Component>
static void ClearPrefabDirty(Entity e) {
  CE_PROFILE_FUNCTION();
  ([&]() {
    if (e.HasComponent<Component>())
      e.GetComponent<Component>().PrefabDirty = false;
  }(), ...);
}

template <typename... Component>
static void ClearPrefabDirty(ComponentGroup<Component...>, Entity e) {
  CE_PROFILE_FUNCTION();
  ClearPrefabDirty<Component...>(e);
}

// Removes components from dst that src no longer has.
template <typename... Component>
static void RemoveIfMissing(Entity dst, Entity src) {
  CE_PROFILE_FUNCTION();
  ([&]() {
    if (dst.HasComponent<Component>() && !src.HasComponent<Component>())
      dst.RemoveComponent<Component>();
  }(), ...);
}

template <typename... Component>
static void RemoveIfMissing(ComponentGroup<Component...>, Entity dst, Entity src) {
  CE_PROFILE_FUNCTION();
  RemoveIfMissing<Component...>(dst, src);
}
}

using namespace PrefabUtil;

bool PrefabManager::TracksOverrides(Entity e) {
  CE_PROFILE_FUNCTION();
  if (!e || !e.GetScene() || e.GetScene()->IsPrefabScene())
    return false;
  for (int guard = 0; e && guard < 256; ++guard) {
    if (e.HasComponent<PrefabLinkComponent>())
      return true;
    const UUID parent = e.GetComponent<RelationshipComponent>().Parent;
    if (parent == 0)
      break;
    e = e.GetScene()->GetEntityByUUID(parent);
  }
  return false;
}

Entity PrefabManager::FindPrefabCounterpart(Entity e) {
  CE_PROFILE_FUNCTION();
  if (!e || !e.GetScene())
    return {};
  Scene *scene = e.GetScene();

  // Up to the nearest instance root, remembering each step as (name, index among same-named siblings).
  std::vector<std::pair<std::string, int>> path;
  Entity cur = e;
  for (int guard = 0; cur && !cur.HasComponent<PrefabLinkComponent>() && guard < 256; ++guard) {
    Entity parent = scene->GetEntityByUUID(cur.GetComponent<RelationshipComponent>().Parent);
    if (!parent)
      return {};
    int index = 0;
    for (UUID sibling : parent.GetComponent<RelationshipComponent>().Children) {
      if (sibling == cur.GetUUID())
        break;
      if (Entity s = scene->GetEntityByUUID(sibling); s && s.GetName() == cur.GetName())
        ++index;
    }
    path.emplace_back(cur.GetName(), index);
    cur = parent;
  }
  if (!cur || !cur.HasComponent<PrefabLinkComponent>())
    return {};

  Ref<Prefab> prefab = AssetManager::GetAsset<Prefab>(cur.GetComponent<PrefabLinkComponent>().PrefabID);
  Ref<Scene> prefabScene = prefab ? prefab->GetScene() : nullptr;
  if (!prefabScene || prefabScene->GetRootEntities().empty())
    return {};

  // And back down through the prefab.
  Entity out = prefabScene->GetEntityByUUID(prefabScene->GetRootEntities()[0]);
  for (auto it = path.rbegin(); out && it != path.rend(); ++it) {
    Entity next;
    int seen = 0;
    for (UUID child : out.GetComponent<RelationshipComponent>().Children) {
      Entity c = prefabScene->GetEntityByUUID(child);
      if (c && c.GetName() == it->first && seen++ == it->second) {
        next = c;
        break;
      }
    }
    out = next;
  }
  return out;
}

bool PrefabManager::TracksOverride(Entity e, bool isPlacementComponent) {
  CE_PROFILE_FUNCTION();
  if (!TracksOverrides(e))
    return false;
  return !(isPlacementComponent && e.HasComponent<PrefabLinkComponent>());
}

void PrefabManager::CreateNewPrefab(const std::filesystem::path &targetDirectory) {
  CE_PROFILE_FUNCTION();
  std::filesystem::path prefabPath =  targetDirectory / "NewPrefab.catprefab";

  int counter = 0;
  while (std::filesystem::exists(prefabPath)) {
    prefabPath =
      targetDirectory / (prefabPath.stem().generic_string() + "_" + std::to_string(++counter) + prefabPath.extension().generic_string());
  }

  Ref<Prefab> newPrefab = CreateRef<Prefab>();
  auto scene = newPrefab->GetScene();
  scene->CreateEntity("New Entity");
  PrefabSerializer::Serialize(prefabPath, newPrefab);

  std::filesystem::path relativePath = std::filesystem::relative(prefabPath, Project::GetAssetDirectory());
  Project::GetActive()->GetEditorAssetManager()->ImportNewAsset(relativePath);

  AddPrefab(newPrefab->GetAssetHandle());
}

void PrefabManager::CreateNewPrefabFromEntity(Entity e, const std::filesystem::path &targetDirectory) {
  CE_PROFILE_FUNCTION();
  if (!e)
    return;

  std::string entityName = e.GetName();
  std::filesystem::path prefabPath = targetDirectory / (entityName + ".catprefab");

  int counter = 0;
  while (std::filesystem::exists(prefabPath)) {
    prefabPath =
      targetDirectory /
      (entityName + "_" + std::to_string(++counter) + ".catprefab");
  }

  Ref<Prefab> newPrefab = CreateRef<Prefab>();
  PrefabSerializer::Serialize(prefabPath, newPrefab, e);

  std::filesystem::path relativePath = std::filesystem::relative(prefabPath, Project::GetAssetDirectory());
  Project::GetActive()->GetEditorAssetManager()->ImportNewAsset(relativePath);

  AddPrefab(newPrefab->GetAssetHandle());
}

void PrefabManager::AddPrefab(const AssetHandle &handle) {
  CE_PROFILE_FUNCTION();
  m_Prefabs.push_back(handle);
}

void PrefabManager::RemovePrefab(const AssetHandle &handle) {
  CE_PROFILE_FUNCTION();
  for (auto it = m_Prefabs.begin(); it != m_Prefabs.end(); it++) {
    if (handle == *it) {
      m_Prefabs.erase(it);
      break;
    }
  }
}

std::unordered_map<UUID, std::vector<std::string>> PrefabManager::GetDirtyEntities(const AssetHandle &prefabID, Entity rootEntity) {
  CE_PROFILE_FUNCTION();
  if (!AssetManager::IsAssetHandleValid(prefabID))
    return {};

  std::unordered_map<UUID, std::vector<std::string>> out;
  Ref<Prefab> prefab = AssetManager::GetAsset<Prefab>(prefabID);

  GetDirtyComponents(rootEntity, &out);

  out[1] = std::vector<std::string>();
  auto &plc = rootEntity.GetComponent<PrefabLinkComponent>();
  for (auto &deletedEntity : plc.DeletedEntities) {
    std::string label = deletedEntity + " (Deleted)";
    out[1].push_back(label);
  }

  return out;
}

void PrefabManager::ApplyOverridesToPrefab(const AssetHandle &prefabID, Entity rootSceneEntity) {
  CE_PROFILE_FUNCTION();
  if (!AssetManager::IsAssetHandleValid(prefabID) || !rootSceneEntity || !rootSceneEntity.GetScene())
    return;

  Ref<Prefab> prefab = AssetManager::GetAsset<Prefab>(prefabID);
  if (!prefab)
    return;

  Ref<Scene> prefabScene = prefab->GetScene();
  if (!prefabScene || prefabScene->m_RootEntities.empty())
    return;

  Entity prefabRoot = prefabScene->GetEntityByUUID(prefabScene->m_RootEntities[0]);
  if (!prefabRoot)
    return;

  SyncPrefabEntityFromSceneRecursive(prefabRoot, rootSceneEntity, true);
  {
    // The other way round: targets inside the instance become the prefab's own entities.
    std::unordered_map<UUID, UUID> remap;
    UIEvents::BuildHierarchyMap(rootSceneEntity, prefabRoot, remap);
    UIEvents::RemapTargets(prefabRoot, remap);
  }
  ClearInstanceOverrideFlagsRecursive(rootSceneEntity);
  // The sync copied whole components, flags included, so the prefab's own copies would be
  // saved still marked as overrides (and show 'P' when the prefab is opened).
  ClearInstanceOverrideFlagsRecursive(prefabRoot);

  // Save updated prefab asset & bump LastUpdated metadata so other instances don't re-pull stale state
  auto assetManager = Project::GetActive()->GetEditorAssetManager();
  Asset::MetaData &metaData = assetManager->GetMetaData(prefabID);
  // SourceFilePath is relative to the asset directory; on its own it resolved against the
  // working directory and the prefab file was never updated.
  PrefabSerializer::Serialize(std::filesystem::absolute(Project::GetAssetDirectory() / metaData.SourceFilePath), prefab);

  Project::GetActive()->GetEditorAssetManager()->SerializeAsset(prefabID);

  if (rootSceneEntity.HasComponent<PrefabLinkComponent>()) {
    Asset::MetaData &metaData = assetManager->GetMetaData(prefabID);
    rootSceneEntity.GetComponent<PrefabLinkComponent>().LastKnownVersion = metaData.Version;
  }
}

// What differs between an instance entity and its prefab: worked out by comparing the two (each
// serialized as the scene file has it), not from edit flags. Edits that set no flag (dragging in
// the viewport, renaming, adding or removing a component, a script's field) were applied by
// "Apply All" but never listed.
void PrefabManager::GetDirtyComponents(Entity entity, std::unordered_map<UUID, std::vector<std::string>> *changeMap) {
  CE_PROFILE_FUNCTION();
  if (!entity)
    return;

  std::vector<std::string> outDirty;
  const Entity source = FindPrefabCounterpart(entity);
  if (!source) {
    outDirty.push_back("Added Object");
  } else {
    try {
      const YAML::Node mine = YAML::Load(SceneSnapshot::Capture(entity));
      const YAML::Node theirs = YAML::Load(SceneSnapshot::Capture(source));
      const bool isRoot = entity.HasComponent<PrefabLinkComponent>();
      // Not overrides: who it is and where it hangs (IDs, links), the instance root's own place
      // and name ("X (Prefab)").
      auto ignored = [&](const std::string &key) {
        return key == "Entity" || key == "RelationshipComponent" || key == "PrefabLinkComponent" ||
               key == "IDComponent" ||
               (isRoot && (key == "TransformComponent" || key == "RectTransformComponent" || key == "NameComponent"));
      };
      // Active and locked as set on it: not as inherited from where it hangs (Active, Locked,
      // Hierarchy*: those follow the parents).
      auto ownState = [](const YAML::Node &node) {
        return node["SelfActive"].as<bool>(true) * 2 + node["SelfLocked"].as<bool>(false);
      };
      // A script's field values are only written once they've been read in (drawn, edited); with
      // none on one side, only whether the script is there can be compared.
      auto scriptFieldsKnown = [](const YAML::Node &script) { return script["Fields"] && script["Fields"].size() > 0; };
      // A component as text, without its bookkeeping (edit and prefab flags).
      auto text = [](const YAML::Node &node) {
        YAML::Emitter out;
        out << node;
        std::stringstream in(out.c_str());
        std::string kept, line;
        while (std::getline(in, line))
          if (line.find("PrefabDirty:") == std::string::npos && line.find("EditDirty:") == std::string::npos &&
              line.find("PrefabAdded:") == std::string::npos && line.find("RuntimeDirty:") == std::string::npos &&
              line.find("DeletedComponents") == std::string::npos)
            kept += line + "\n";
        return kept;
      };
      // "SpriteRendererComponent" -> "Sprite Renderer"
      auto label = [](std::string key) {
        if (key.size() > 9 && key.ends_with("Component"))
          key.resize(key.size() - 9);
        std::string spaced;
        for (size_t i = 0; i < key.size(); ++i) {
          if (i > 0 && std::isupper((unsigned char)key[i]) && std::islower((unsigned char)key[i - 1]))
            spaced += ' ';
          spaced += key[i];
        }
        return spaced;
      };
      auto scripts = [](const YAML::Node &container) {
        std::map<std::string, YAML::Node> byClass;
        if (container && container.IsSequence())
          for (const auto &entry : container)
            if (auto sc = entry["ScriptComponent"])
              byClass[sc["ClassName"].as<std::string>("")] = sc;
        return byClass;
      };

      for (const auto &kv : mine) {
        const std::string key = kv.first.as<std::string>();
        if (ignored(key))
          continue;
        if (key == "ScriptComponentContainer") {
          const auto ours = scripts(kv.second), prefabs = scripts(theirs[key]);
          for (const auto &[name, node] : ours) {
            auto it = prefabs.find(name);
            if (it == prefabs.end())
              outDirty.push_back(name + " (Added)");
            else if (scriptFieldsKnown(node) && scriptFieldsKnown(it->second) && text(node) != text(it->second))
              outDirty.push_back(name);
          }
          for (const auto &[name, node] : prefabs)
            if (!ours.contains(name))
              outDirty.push_back(name + " (Removed)");
          continue;
        }
        if (!theirs[key])
          outDirty.push_back(label(key) + " (Added)");
        else if (key == "ObjectStateComponent" ? ownState(kv.second) != ownState(theirs[key]) : text(kv.second) != text(theirs[key]))
          outDirty.push_back(key == "ObjectStateComponent" ? "Active / Locked" : label(key));
      }
      for (const auto &kv : theirs) {
        const std::string key = kv.first.as<std::string>();
        if (ignored(key) || mine[key])
          continue;
        if (key == "ScriptComponentContainer") {
          for (const auto &[name, node] : scripts(kv.second))
            outDirty.push_back(name + " (Removed)");
          continue;
        }
        outDirty.push_back(label(key) + " (Removed)");
      }
    } catch (const std::exception &e) {
      CE_API_WARN("Prefab overrides: couldn't compare '{}': {}", entity.GetName(), e.what());
    }
  }

  changeMap->emplace(entity.GetUUID(), outDirty);
  auto &rc = entity.GetComponent<RelationshipComponent>();
  for (auto &child : rc.Children) {
    Entity childEntity = entity.GetScene()->GetEntityByUUID(child);
    GetDirtyComponents(childEntity, changeMap);
  }
}


void PrefabManager::CopyComponentsToPrefabEntity(Entity dstPrefabEntity, Entity srcSceneEntity, bool isRoot) {
  CE_PROFILE_FUNCTION();
  if (!dstPrefabEntity || !srcSceneEntity)
    return;

  TransformComponent storedTC = dstPrefabEntity.GetComponent<TransformComponent>();
  std::optional<RectTransformComponent> storedRT;
  if (isRoot && dstPrefabEntity.HasComponent<RectTransformComponent>())
    storedRT = dstPrefabEntity.GetComponent<RectTransformComponent>();

  CopyComponentIfExists(PrefabComponents{}, dstPrefabEntity, srcSceneEntity);

  // The instance's placement (root Transform/RectTransform) isn't part of the prefab.
  if (isRoot) {
    dstPrefabEntity.GetComponent<TransformComponent>() = storedTC;
    if (storedRT && dstPrefabEntity.HasComponent<RectTransformComponent>())
      dstPrefabEntity.GetComponent<RectTransformComponent>() = *storedRT;
  }

  if (dstPrefabEntity.HasComponent<ScriptComponentContainer>()) {
    ScriptEngine::GetMutable().CopyScriptFields(srcSceneEntity, dstPrefabEntity, /*keepEdits*/ false);
  }

  // Remove components that exist on the prefab entity but were removed from the scene entity
  RemoveIfMissing(PrefabComponents{}, dstPrefabEntity, srcSceneEntity);}

void PrefabManager::SyncPrefabEntityFromSceneRecursive(Entity dstPrefabEntity, Entity srcSceneEntity, bool isRoot) {
  CE_PROFILE_FUNCTION();
  if (!dstPrefabEntity || !srcSceneEntity)
    return;

  CopyComponentsToPrefabEntity(dstPrefabEntity, srcSceneEntity, isRoot);

  Scene *prefabScene = dstPrefabEntity.GetScene();

  // Copies, not references: creating a prefab child below adds components to the prefab
  // scene's registry, which can reallocate its RelationshipComponent storage. Holding
  // `auto &dstRel` across that wrote through freed memory when a new entity was applied.
  const std::vector<UUID> srcChildren = srcSceneEntity.GetComponent<RelationshipComponent>().Children;
  std::vector<UUID> unmatchedPrefabChildren = dstPrefabEntity.GetComponent<RelationshipComponent>().Children;

  std::vector<UUID> updatedPrefabChildren;
  updatedPrefabChildren.reserve(srcChildren.size());

  for (UUID srcChildUUID : srcChildren) {
    Entity srcChild = srcSceneEntity.GetScene()->GetEntityByUUID(srcChildUUID);
    if (!srcChild)
      continue;

    // By name (NameComponent). The Tag defaults to "None" on every entity, so matching on it
    // paired children up arbitrarily and named new prefab children "None".
    const std::string srcChildName = srcChild.GetName();

    // Match an existing prefab child by name first
    UUID matchedPrefabChildUUID = 0;
    for (auto it = unmatchedPrefabChildren.begin(); it != unmatchedPrefabChildren.end(); ++it) {
      Entity candidate = prefabScene->GetEntityByUUID(*it);
      if (candidate && candidate.GetName() == srcChildName) {
        matchedPrefabChildUUID = *it;
        unmatchedPrefabChildren.erase(it);
        break;
      }
    }

    Entity dstChild;
    if (matchedPrefabChildUUID != 0) {
      dstChild = prefabScene->GetEntityByUUID(matchedPrefabChildUUID);
    } else {
      dstChild = prefabScene->CreateEntity(srcChildName, dstPrefabEntity.GetUUID());
    }

    if (dstChild) {
      dstChild.GetComponent<RelationshipComponent>().Parent = dstPrefabEntity.GetUUID();
      updatedPrefabChildren.push_back(dstChild.GetUUID());
      SyncPrefabEntityFromSceneRecursive(dstChild, srcChild, false);
    }
  }

  // Delete prefab child entities that were removed from the scene hierarchy
  for (UUID leftoverChildUUID : unmatchedPrefabChildren) {
    Entity leftoverChild = prefabScene->GetEntityByUUID(leftoverChildUUID);
    if (leftoverChild) {
      prefabScene->DeleteEntity(leftoverChild);
    }
  }

  dstPrefabEntity.GetComponent<RelationshipComponent>().Children = std::move(updatedPrefabChildren);
}

void PrefabManager::ClearInstanceOverrideFlagsRecursive(Entity current) {
  CE_PROFILE_FUNCTION();
  if (!current)
    return;

  ClearPrefabDirty<NameComponent>(current);
  ClearPrefabDirty(PrefabComponents{}, current);

  if (current.HasComponent<PrefabLinkComponent>()) {
    auto &plc = current.GetComponent<PrefabLinkComponent>();
    plc.PrefabDirty = false;
    plc.DeletedEntities.clear();
  }

  if (current.HasComponent<ObjectStateComponent>()) {
    auto &osc = current.GetComponent<ObjectStateComponent>();
    osc.PrefabAdded = false;
    osc.DeletedComponents.clear();
  }

  if (current.HasComponent<ScriptComponentContainer>()) {
    for (auto &sc : current.GetComponent<ScriptComponentContainer>().Scripts)
      sc.PrefabDirty = false;
  }

  if (current.HasComponent<RelationshipComponent>()) {
    std::vector<UUID> childSnapshot = current.GetComponent<RelationshipComponent>().Children;
    for (UUID childUUID : childSnapshot) {
      Entity child = current.GetScene()->GetEntityByUUID(childUUID);
      if (child) {
        ClearInstanceOverrideFlagsRecursive(child);
      }
    }
  }
}

} // namespace CatEngine
