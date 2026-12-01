#pragma once

#include "CatScriptCore/InternalCalls/InternalCalls.h"

#include <cstdint>
#include <ostream>
#include <string>

namespace CatEngine {

// An object's interaction layer, by name (Project Settings > Layers): what it collides with.
// Setting it while the game runs moves its body to that layer.
struct Layer {
  // Whether it belongs to an object (one from a missing component or field is empty).
  explicit operator bool() const { return m_EntityID != 0; }
protected:
  uint64_t m_EntityID = 0;

public:
  Layer(const uint64_t &entityID) : m_EntityID(entityID) {}

  operator const char *() const { return m_EntityID == 0 ? "" : Object_GetLayer(m_EntityID); }
  bool operator==(const std::string &other) const { return m_EntityID != 0 && other == Object_GetLayer(m_EntityID); }
  bool operator==(const char *other) const { return other && *this == std::string(other); }
  Layer &operator=(const std::string &other) {
    if (m_EntityID != 0)
      Object_SetLayer(m_EntityID, other.c_str());
    return *this;
  }
};

} // namespace CatEngine

inline std::ostream &operator<<(std::ostream &os, const CatEngine::Layer &proxy) { return os << (const char *)proxy; }
