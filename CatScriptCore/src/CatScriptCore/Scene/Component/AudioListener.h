#pragma once

#include "CatScriptCore/InternalCalls/InternalCalls.h"
#include "CatScriptCore/Scene/Component/Property.h"

#include <cstdint>

namespace CatEngine {

// Where the game hears from (the first active one; without one, the primary camera).
struct AudioListener {
  explicit operator bool() const { return m_EntityID != 0; }
public:
  AudioListener() = default;
  AudioListener(uint64_t entityID) : m_EntityID(entityID) {}

  Property<bool> active() const { return {m_EntityID, AudioListener_GetActive, AudioListener_SetActive}; }

  static constexpr const char *TypeName = "AudioListener";
  uint64_t GetEntityID() const { return m_EntityID; }
  template <typename F> void ForEachField(F &&field) const { field("active", active()); }

private:
  uint64_t m_EntityID = 0;
};

}
