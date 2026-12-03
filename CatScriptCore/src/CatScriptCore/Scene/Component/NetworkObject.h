#pragma once

#include <cstdint>

namespace CatEngine {

// The Network Object component: the object is the same on every peer (its settings are in the
// Inspector). Network:: acts on it: GetOwner, HasAuthority, RequestOwnership... Scripts check for
// it with HasComponent<NetworkObject>(). (API 17)
struct NetworkObject {
  explicit operator bool() const { return m_EntityID != 0; }
  NetworkObject() = default;
  NetworkObject(uint64_t entityID) : m_EntityID(entityID) {}

  static constexpr const char *TypeName = "NetworkObject";
  uint64_t GetEntityID() const { return m_EntityID; }
  template <typename F> void ForEachField(F &&) const {}

private:
  uint64_t m_EntityID = 0;
};

} // namespace CatEngine
