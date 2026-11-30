#pragma once

#include "CatEngine/Core/UUID.h"

namespace CatEngine {

class Scene;
class Entity;

// Entity snapshots as YAML, used by undo/redo, multi-object editing and duplicate/paste.
namespace SceneSnapshot {

// One entity on its own: its components and its parent/child IDs (children aren't nested).
// Doesn't touch the components' "unsaved" markers.
std::string Capture(Entity e);

// Puts entities back exactly as captured (empty YAML = the entity shouldn't exist): destroys
// each as it is now, recreates it, then restores parents and child order. Every entity named
// is handled together, so they may reference each other.
void Restore(const Ref<Scene> &scene, const std::vector<std::pair<UUID, std::string>> &records);

// A copy of `source` and everything under it, with fresh IDs (references inside the copy, such
// as button event targets, follow), placed under `parent` (0 = the root). The copy's root gets
// `nameSuffix` appended.
Entity CloneSubtree(const Ref<Scene> &scene, Entity source, UUID parent, const std::string &nameSuffix);

// Multi-object editing: the fields that changed on `edited` between `before` and `after` are
// written onto each of `others` that has the same component. Other fields are left alone.
void PropagateEdits(const Ref<Scene> &scene, const std::string &before, const std::string &after,
                    const std::vector<UUID> &others);

} // namespace SceneSnapshot
} // namespace CatEngine
