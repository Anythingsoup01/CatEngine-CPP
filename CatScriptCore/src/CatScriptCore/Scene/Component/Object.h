#pragma once

#include "Layer.h"
#include "Tag.h"
#include "Transform.h"

#include "CatScriptCore/InternalCalls/InternalCalls.h"

#include <cstdint>

namespace CatEngine {

class Object {
protected:
  uint64_t m_EntityID = 0;

public:
  Object() = default;
  Object(uint64_t entityID) : m_EntityID(entityID) {}

  Object FindObjectByName(const std::string &name) { return Object_FindObjectByName(name.c_str()); }

  Transform transform() { return Transform{m_EntityID}; }

  Tag tag() { return Tag{m_EntityID}; }

  Layer layer() { return Layer{m_EntityID}; }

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
