#pragma once

#include "Layer.h"
#include "Tag.h"
#include "Transform.h"

#include "CatScriptCore/InternalCalls/InternalCalls.h"

#include <cstdint>
#include <string>
#include <vector>

namespace CatEngine {

class Object {
protected:
  uint64_t m_EntityID = 0;

public:
  Object() = default;
  Object(uint64_t entityID) : m_EntityID(entityID) {}

  // ---- Finding objects in the scene ----
  // The first object with the name / tag (an empty Object if there's none: check with `if`).
  static Object FindObjectByName(const std::string &name) {
    return Object_FindObjectByName ? Object(Object_FindObjectByName(name.c_str())) : Object();
  }
  static std::vector<Object> FindObjectsByName(const std::string &name) {
    return Collect(Object_FindObjectsByName, name);
  }
  static Object FindObjectWithTag(const std::string &tag) {
    const std::vector<Object> found = FindObjectsWithTag(tag);
    return found.empty() ? Object() : found.front();
  }
  static std::vector<Object> FindObjectsWithTag(const std::string &tag) { return Collect(Object_FindObjectsWithTag, tag); }

  Transform transform() { return Transform{m_EntityID}; }

  Tag tag() { return Tag{m_EntityID}; }

  Layer layer() { return Layer{m_EntityID}; }

  // Which render layers it's on: a bit each (bit 0 Default; names in Project Settings > Layers). A
  // camera draws what's on a layer in its culling_mask. `children`: its descendants too. (API 17)
  uint32_t GetRenderLayers() const { return m_EntityID ? Object_GetRenderLayers(m_EntityID) : 0u; }
  void SetRenderLayers(uint32_t layers, bool children = false) const {
    if (m_EntityID)
      Object_SetRenderLayers(m_EntityID, layers, children);
  }

  // For the engine's components (AllComponents.h defines them, one per component).
  template <typename T> bool HasComponent();
  template <typename T> T GetComponent();

  // Active in the scene: its own toggle and every parent's. SetActive changes its own toggle.
  bool IsActive() const { return m_EntityID != 0 && Object_IsActive(m_EntityID); }
  bool IsActiveSelf() const { return m_EntityID != 0 && Object_IsActiveSelf(m_EntityID); }
  void SetActive(bool active) {
    if (m_EntityID != 0)
      Object_SetActive(m_EntityID, active);
  }

  // ---- Hierarchy ----
  // Its parent (empty at the scene's root).
  Object GetParent() const { return m_EntityID && Object_GetParent ? Object(Object_GetParent(m_EntityID)) : Object(); }
  // Moves it under `parent` (an empty Object: to the scene's root), keeping where it is in the
  // world. Ignored if `parent` is itself or one of its children.
  void SetParent(const Object &parent) {
    if (m_EntityID && Object_SetParent)
      Object_SetParent(m_EntityID, parent.m_EntityID);
  }
  // The top of its hierarchy (itself at the root).
  Object GetRoot() const {
    Object current = *this;
    for (Object parent = current.GetParent(); parent; parent = parent.GetParent())
      current = parent;
    return current;
  }
  size_t GetChildCount() const { return m_EntityID && Object_GetChildCount ? Object_GetChildCount(m_EntityID) : 0; }
  // Its index-th child, in the hierarchy's order (empty past the last).
  Object GetChild(size_t index) const {
    return m_EntityID && Object_GetChild ? Object(Object_GetChild(m_EntityID, (uint32_t)index)) : Object();
  }
  std::vector<Object> GetChildren() const {
    std::vector<Object> children;
    const size_t count = GetChildCount();
    children.reserve(count);
    for (size_t i = 0; i < count; ++i)
      if (Object child = GetChild(i))
        children.push_back(child);
    return children;
  }
  // Everything below it: its children, then theirs (nearest first).
  std::vector<Object> GetDescendants() const {
    std::vector<Object> all = GetChildren();
    for (size_t i = 0; i < all.size(); ++i)
      for (const Object &child : all[i].GetChildren())
        all.push_back(child);
    return all;
  }
  // Somewhere below `ancestor` (not just directly).
  bool IsChildOf(const Object &ancestor) const {
    if (!ancestor)
      return false;
    for (Object parent = GetParent(); parent; parent = parent.GetParent())
      if (parent == ancestor)
        return true;
    return false;
  }
  // Somewhere above `descendant`.
  bool IsParentOf(const Object &descendant) const { return descendant.IsChildOf(*this); }

  // ---- Searching down (its children, then theirs: the nearest match first) ----
  // `recursive` false: its direct children only.
  Object FindChildByName(const std::string &name, bool recursive = true) const {
    return FirstBelow([&](const Object &o) { return o.GetName() == name; }, recursive);
  }
  std::vector<Object> FindChildrenByName(const std::string &name, bool recursive = true) const {
    return AllBelow([&](const Object &o) { return o.GetName() == name; }, recursive);
  }
  Object FindChildWithTag(const std::string &tag, bool recursive = true) const {
    return FirstBelow([&](const Object &o) { return o.TagName() == tag; }, recursive);
  }
  std::vector<Object> FindChildrenWithTag(const std::string &tag, bool recursive = true) const {
    return AllBelow([&](const Object &o) { return o.TagName() == tag; }, recursive);
  }
  template <typename T> Object FindChildWithComponent(bool recursive = true) const {
    return FirstBelow([](const Object &o) { return Object(o).HasComponent<T>(); }, recursive);
  }
  template <typename T> Object FindChildWithScript(bool recursive = true) const {
    return FirstBelow([](const Object &o) { return Object(o).HasScript<T>(); }, recursive);
  }

  // ---- Searching up (its parent, then its parent's...) ----
  Object FindParentByName(const std::string &name) const {
    return FirstAbove([&](const Object &o) { return o.GetName() == name; });
  }
  Object FindParentWithTag(const std::string &tag) const {
    return FirstAbove([&](const Object &o) { return o.TagName() == tag; });
  }
  template <typename T> Object FindParentWithComponent() const {
    return FirstAbove([](const Object &o) { return Object(o).HasComponent<T>(); });
  }
  template <typename T> Object FindParentWithScript() const {
    return FirstAbove([](const Object &o) { return Object(o).HasScript<T>(); });
  }

  // ---- Components and scripts nearby (this object first, then below / above it) ----
  // An empty component (false in an `if`) / null script if none has one.
  template <typename T> T GetComponentInChildren() const {
    Object self = *this;
    if (self.HasComponent<T>())
      return self.GetComponent<T>();
    Object found = FindChildWithComponent<T>();
    return found ? found.GetComponent<T>() : T();
  }
  template <typename T> T GetComponentInParent() const {
    Object self = *this;
    if (self.HasComponent<T>())
      return self.GetComponent<T>();
    Object found = FindParentWithComponent<T>();
    return found ? found.GetComponent<T>() : T();
  }
  template <typename T> T *GetScriptInChildren() const {
    Object self = *this;
    if (T *script = self.GetScript<T>())
      return script;
    Object found = FindChildWithScript<T>();
    return found ? found.GetScript<T>() : nullptr;
  }
  template <typename T> T *GetScriptInParent() const {
    Object self = *this;
    if (T *script = self.GetScript<T>())
      return script;
    Object found = FindParentWithScript<T>();
    return found ? found.GetScript<T>() : nullptr;
  }

  std::string GetName() const { return m_EntityID != 0 ? std::string(Object_GetName(m_EntityID)) : std::string(); }
  void SetName(const std::string &name) {
    if (m_EntityID != 0)
      Object_SetName(m_EntityID, name.c_str());
  }

  operator uint64_t () { return m_EntityID; }
  operator uint64_t() const { return m_EntityID; }

  operator bool() { return m_EntityID != 0; }
  operator bool() const { return m_EntityID != 0; }

  bool operator==(const Object &rhs) { return m_EntityID == rhs.m_EntityID; }
  const bool operator==(const Object &rhs) const { return m_EntityID == rhs.m_EntityID; }

  bool operator!=(const Object &rhs) { return m_EntityID != rhs.m_EntityID; }
  const bool operator!=(const Object &rhs) const { return m_EntityID != rhs.m_EntityID; }


private:
  std::string TagName() const {
    const char *tag = m_EntityID && Object_GetTag ? Object_GetTag(m_EntityID) : nullptr;
    return tag ? std::string(tag) : std::string();
  }
  template <typename Matches> Object FirstBelow(Matches &&matches, bool recursive) const {
    std::vector<Object> queue = GetChildren();
    for (size_t i = 0; i < queue.size(); ++i) {
      if (matches(queue[i]))
        return queue[i];
      if (recursive)
        for (const Object &child : queue[i].GetChildren())
          queue.push_back(child);
    }
    return Object();
  }
  template <typename Matches> std::vector<Object> AllBelow(Matches &&matches, bool recursive) const {
    std::vector<Object> queue = GetChildren(), found;
    for (size_t i = 0; i < queue.size(); ++i) {
      if (matches(queue[i]))
        found.push_back(queue[i]);
      if (recursive)
        for (const Object &child : queue[i].GetChildren())
          queue.push_back(child);
    }
    return found;
  }
  template <typename Matches> Object FirstAbove(Matches &&matches) const {
    for (Object parent = GetParent(); parent; parent = parent.GetParent())
      if (matches(parent))
        return parent;
    return Object();
  }
  // Every object a scene-wide search finds (asked twice: how many, then them).
  static std::vector<Object> Collect(uint32_t (*find)(const char *, uint64_t *, uint32_t), const std::string &key) {
    std::vector<Object> objects;
    if (!find)
      return objects;
    std::vector<uint64_t> ids(find(key.c_str(), nullptr, 0));
    if (ids.empty())
      return objects;
    ids.resize(find(key.c_str(), ids.data(), (uint32_t)ids.size()));
    for (uint64_t id : ids)
      objects.emplace_back(id);
    return objects;
  }

public:
  template <typename T>
  bool HasScript() {
    std::string scriptName = typeid(T).name();
    return Object_HasScript(m_EntityID, scriptName.c_str());
  }

  template <typename T> T *GetScript() {
    if (!HasScript<T>())
      return nullptr;

    const char *scriptName = typeid(T).name();
    void *rawMemory = Object_GetScript(m_EntityID, scriptName);
    return reinterpret_cast<T *>(rawMemory);
  }
};
} // namespace CatEngine
