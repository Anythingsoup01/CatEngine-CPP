#pragma once

#include "CatScriptCore/InternalCalls/InternalCalls.h"

#include <cstdint>
#include <ostream>
#include <string>

namespace CatEngine {

// An object's tag: reads and writes go through the engine.
struct Tag {
  // Whether it belongs to an object (one from a missing component or field is empty).
  explicit operator bool() const { return m_EntityID != 0; }
public:
  Tag(const uint64_t &entityID) : m_EntityID(entityID) {}

  operator const char *() const { return m_EntityID == 0 ? "" : Object_GetTag(m_EntityID); }
  bool operator==(const std::string &other) const { return m_EntityID != 0 && other == Object_GetTag(m_EntityID); }
  bool operator==(const char *other) const { return other && *this == std::string(other); }
  Tag &operator=(const std::string &other) {
    if (m_EntityID != 0)
      Object_SetTag(m_EntityID, other.c_str());
    return *this;
  }

private:
  uint64_t m_EntityID = 0;
};

} // namespace CatEngine

inline std::ostream &operator<<(std::ostream &os, const CatEngine::Tag &proxy) { return os << (const char *)proxy; }
