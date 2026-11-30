#pragma once

#include "CatScriptCore/Scene/Component/Object.h"

#include <cstdint>

namespace CatEngine {

// A reference to another object (an entity ID on the engine side).
struct ObjectProperty {
public:
  using Getter = void (*)(uint64_t, uint64_t *);
  using Setter = void (*)(uint64_t, uint64_t *);

  ObjectProperty(uint64_t entityID, Getter get, Setter set) : m_EntityID(entityID), m_Get(get), m_Set(set) {}

  operator Object() const {
    uint64_t id = 0;
    if (m_EntityID != 0 && m_Get)
      m_Get(m_EntityID, &id);
    return Object(id);
  }

  ObjectProperty &operator=(const Object &object) {
    if (m_EntityID != 0 && m_Set) {
      uint64_t id = (uint64_t)object;
      m_Set(m_EntityID, &id);
    }
    return *this;
  }

private:
  uint64_t m_EntityID;
  Getter m_Get;
  Setter m_Set;
};

} // namespace CatEngine
