#include "Tag.h"

std::ostream& operator<<(std::ostream& os, const CatEngine::Tag& proxy)
{
    std::string tagStr((std::string)proxy);
    os << tagStr;
    return os;
}
CatEngine::Tag::operator const char *() const {
  if (m_EntityID == 0)
    return "\0";
  return Object_GetTag(m_EntityID);
}
bool CatEngine::Tag::operator==(const std::string &other) const {
  if (m_EntityID == 0)
    return false;
  std::string thisStr = Object_GetTag(m_EntityID);

  if (thisStr == other)
    return true;

  return false;
}
bool CatEngine::Tag::operator==(const char *other) const {
  if (m_EntityID == 0)
    return false;
  std::string thisStr = Object_GetTag(m_EntityID);
  std::string otherStr(other);
  if (thisStr == otherStr)
    return true;

  return false;
}
CatEngine::Tag &CatEngine::Tag::operator=(const std::string &other) {
  if (m_EntityID == 0)
    return *this;
  Object_SetTag(m_EntityID, other.c_str());
  return *this;
}
