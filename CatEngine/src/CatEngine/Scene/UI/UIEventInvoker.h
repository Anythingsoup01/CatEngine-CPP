#pragma once

#include "CatEngine/Core/UUID.h"
#include "CatEngine/Scene/Components/UI/UIEvents.h"

#include <functional>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace CatEngine {

class Entity;

// A property an event call can set. Id is what gets saved ("Component.Property").
struct UIProperty {
  const char *Id;
  const char *Component; // grouping in the picker
  const char *Name;
  UIArgType Type;
  std::function<bool(Entity)> Has;
  std::function<void(Entity, const UIArgument &)> Set;
  std::function<void(Entity, UIArgument &)> Get; // current value, used as the default argument
};

namespace UIEvents {

const std::vector<UIProperty> &Properties();
const UIProperty *FindProperty(std::string_view id);

// The entity a call acts on: its Target, or `owner` when Target is 0.
Entity ResolveTarget(Entity owner, const UIPersistentCall &call);

// Runs every enabled, configured call. Calls on missing targets or members are skipped.
void Invoke(Entity owner, const UIEventList &list);

// Text for the editor, e.g. "Text.Text" or "Door.Open(float)".
std::string DescribeMember(const UIPersistentCall &call);

// ---- Prefab support ----
// Event targets are entity UUIDs, and prefab instances get fresh UUIDs. These map one copy of a
// hierarchy onto another (children matched by name, as prefab sync does) and rewrite targets
// that point inside it.
void BuildHierarchyMap(Entity from, Entity to, std::unordered_map<UUID, UUID> &map);
void RemapTargets(Entity root, const std::unordered_map<UUID, UUID> &map);

} // namespace UIEvents
} // namespace CatEngine
