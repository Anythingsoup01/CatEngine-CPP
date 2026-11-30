#pragma once

#include <cstdint>
namespace CatEngine {

struct Relationship {
protected:
  uint64_t m_EntityID;
public:
  Relationship(const uint64_t entityID): m_EntityID(entityID) {}
  static constexpr const char *TypeName = "Relationship";
  uint64_t GetEntityID() const { return m_EntityID; }
  // Every field as (name, value), for printing (see Core/Formatter.h).
  template <typename F> void ForEachField(F &&) const {}
};

}
