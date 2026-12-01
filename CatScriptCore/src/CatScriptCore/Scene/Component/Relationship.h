#pragma once

#include <cstdint>
namespace CatEngine {

struct Relationship {
  // Whether it belongs to an object (one from a missing component or field is empty).
  explicit operator bool() const { return m_EntityID != 0; }
protected:
  uint64_t m_EntityID = 0;
public:
  Relationship(const uint64_t entityID): m_EntityID(entityID) {}
  static constexpr const char *TypeName = "Relationship";
  uint64_t GetEntityID() const { return m_EntityID; }
  // Every field as (name, value), for printing (see Core/Formatter.h).
  template <typename F> void ForEachField(F &&) const {}
};

}
