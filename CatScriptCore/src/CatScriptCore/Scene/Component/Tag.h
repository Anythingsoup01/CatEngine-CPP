#pragma once

#include "CatScriptCore/InternalCalls/InternalCalls.h"
#include <cstdint>
namespace CatEngine {
struct Tag {
public:
  Tag(const uint64_t &entityID) : m_EntityID(entityID) {}

  operator const char *() const;

  bool operator==(const std::string &other) const;

  bool operator==(const char *other) const;

  Tag &operator=(const std::string &other);

private:
  uint64_t m_EntityID;
};
} // namespace CatEngine

std::ostream &operator<<(std::ostream &os, const CatEngine::Tag &proxy);
