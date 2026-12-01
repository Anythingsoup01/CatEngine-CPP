#include "cepch.h" // IWYU pragma: keep
#include "PrefabManager.h"

#include "CatEngine/Scene/UI/UIEventInvoker.h"

#include "PrefabSerializer.h"

#include "CatEngine/AssetManager/AssetManager.h"
#include "CatEngine/Project/Project.h"
#include "CatEngine/Scene/Entity.h"
#include "CatEngine/Scripting/ScriptEngine.h"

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
    PanelComponent,
    TextComponent,
    SliderComponent,
    DropdownComponent,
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

void PrefabManager::GetDirtyComponents(Entity entity, std::unordered_map<UUID, std::vector<std::string>> *changeMap) {
  CE_PROFILE_FUNCTION();
  if (!entity)
    return;

  std::vector<std::string> outDirty;

  AddIfDirty<TransformComponent>(entity, outDirty, "Transform");
  AddIfDirty<RectTransformComponent>(entity, outDirty, "Rect Transform");
  AddIfDirty<CanvasComponent>(entity, outDirty, "Canvas");
  AddIfDirty<CanvasGroupComponent>(entity, outDirty, "Canvas Group");
  AddIfDirty<PanelComponent>(entity, outDirty, "Panel");
  AddIfDirty<TextComponent>(entity, outDirty, "Text");
  AddIfDirty<SliderComponent>(entity, outDirty, "Slider");
  AddIfDirty<DropdownComponent>(entity, outDirty, "Dropdown");
  AddIfDirty<ButtonVisualComponent>(entity, outDirty, "Button");
  AddIfDirty<SelectableComponent>(entity, outDirty, "Selectable");
  AddIfDirty<EventSystemComponent>(entity, outDirty, "Event Listener");
  AddIfDirty<SpriteRendererComponent>(entity, outDirty, "Sprite Renderer");
  AddIfDirty<CircleRendererComponent>(entity, outDirty, "Circle Renderer");
  AddIfDirty<MeshRendererComponent>(entity, outDirty, "Mesh Renderer");
  AddIfDirty<DirectionalLightComponent>(entity, outDirty, "Directional Light");
  AddIfDirty<PointLightComponent>(entity, outDirty, "Point Light");
  AddIfDirty<SpotLightComponent>(entity, outDirty, "Spot Light");
  AddIfDirty<CameraComponent>(entity, outDirty, "Camera");
  AddIfDirty<Rigidbody2DComponent>(entity, outDirty, "Rigidbody 2D");
  AddIfDirty<BoxCollider2DComponent>(entity, outDirty, "Box Collider 2D");
  AddIfDirty<CircleCollider2DComponent>(entity, outDirty, "Circle Collider 2D");
  AddIfDirty<Rigidbody3DComponent>(entity, outDirty, "Rigidbody 3D");
  AddIfDirty<BoxCollider3DComponent>(entity, outDirty, "Box Collider 3D");
  AddIfDirty<SphereCollider3DComponent>(entity, outDirty, "Sphere Collider 3D");
  AddIfDirty<CapsuleCollider3DComponent>(entity, outDirty, "Capsule Collider 3D");
  AddIfDirty<MeshCollider3DComponent>(entity, outDirty, "Mesh Collider 3D");
  AddIfDirty<TagComponent>(entity, outDirty, "Tag");
  AddIfDirty<LayerComponent>(entity, outDirty, "Layer");

  // Scripts report per script, not per container
  if (entity.HasComponent<ScriptComponentContainer>()) {
    auto &scc = entity.GetComponent<ScriptComponentContainer>();
    if (scc.PrefabDirty) {
      for (auto &sc : scc.Scripts)
        if (sc.PrefabDirty)
          outDirty.push_back(sc.ClassName);
    }
  }

  if (entity.HasComponent<ObjectStateComponent>()) {
    auto &osc = entity.GetComponent<ObjectStateComponent>();
    if (osc.PrefabDirty)
      outDirty.push_back("Object State");
    if (osc.PrefabAdded)
      outDirty.push_back("New Component");

    for (auto &deletedComponent : osc.DeletedComponents)
      outDirty.push_back(deletedComponent + " (Deleted)");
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
    ScriptEngine::GetMutable().CopyScriptFields(srcSceneEntity, dstPrefabEntity);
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
