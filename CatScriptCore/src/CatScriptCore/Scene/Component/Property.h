#pragma once

#include "CatScriptCore/Asset/Texture.h"
#include "CatScriptCore/Types/Vector.h"

#include <cstdint>
#include <string>

// Script-side proxies for one component field each: reading converts through the engine's getter,
// assigning goes through its setter.
//
//   float size = text.fontSize();   // read
//   text.fontSize() = 32.0f;        // write
//   slider.value() += 0.1f;         // read-modify-write
//
// A proxy for an object without the component reads defaults and ignores writes (the engine side
// checks), so scripts don't crash on a missing component.

namespace CatEngine {

template <typename V> struct VectorElement;

template <typename T> struct Property {
public:
  using Getter = void (*)(uint64_t, T *);
  using Setter = void (*)(uint64_t, T *);

  Property(uint64_t entityID, Getter get, Setter set) : m_EntityID(entityID), m_Get(get), m_Set(set) {}

  operator T() const {
    T value{};
    if (m_EntityID != 0 && m_Get)
      m_Get(m_EntityID, &value);
    return value;
  }

  Property &operator=(const T &value) {
    if (m_EntityID != 0 && m_Set) {
      T copy = value;
      m_Set(m_EntityID, &copy);
    }
    return *this;
  }

  Property &operator=(const Property &other) { return *this = (T)other; }

  T get() const { return *this; }

  // One component of a vector property: transform.position().x() = 5.0f;
  VectorElement<T> x() const
    requires requires(T v) { v.X; }
  {
    return {*this, 0};
  }
  VectorElement<T> y() const
    requires requires(T v) { v.Y; }
  {
    return {*this, 1};
  }
  VectorElement<T> z() const
    requires requires(T v) { v.Z; }
  {
    return {*this, 2};
  }
  VectorElement<T> w() const
    requires requires(T v) { v.A; }
  {
    return {*this, 3};
  }

  Property &operator+=(const T &v)
    requires requires(T a, T b) { a + b; }
  {
    return *this = (T)*this + v;
  }

  Property &operator-=(const T &v)
    requires requires(T a, T b) { a - b; }
  {
    return *this = (T)*this - v;
  }

private:
  uint64_t m_EntityID;
  Getter m_Get;
  Setter m_Set;
};

// One float of a vector property: reads the whole vector, writes it back with that component changed.
template <typename V> struct VectorElement {
public:
  VectorElement(const Property<V> &parent, int index) : m_Parent(parent), m_Index(index) {}

  operator float() const {
    V v = m_Parent;
    return (&v.X)[m_Index];
  }

  VectorElement &operator=(float value) {
    V v = m_Parent;
    (&v.X)[m_Index] = value;
    m_Parent = v;
    return *this;
  }

  VectorElement &operator+=(float value) { return *this = (float)*this + value; }
  VectorElement &operator-=(float value) { return *this = (float)*this - value; }

private:
  Property<V> m_Parent;
  int m_Index;
};

// An enum field: stored as int32 on the engine side.
template <typename E> struct EnumProperty {
public:
  using Getter = void (*)(uint64_t, int32_t *);
  using Setter = void (*)(uint64_t, int32_t *);

  EnumProperty(uint64_t entityID, Getter get, Setter set) : m_EntityID(entityID), m_Get(get), m_Set(set) {}

  operator E() const {
    int32_t value = 0;
    if (m_EntityID != 0 && m_Get)
      m_Get(m_EntityID, &value);
    return (E)value;
  }

  EnumProperty &operator=(E value) {
    if (m_EntityID != 0 && m_Set) {
      int32_t v = (int32_t)value;
      m_Set(m_EntityID, &v);
    }
    return *this;
  }

  bool operator==(E other) const { return (E)*this == other; }
  bool operator!=(E other) const { return (E)*this != other; }

private:
  uint64_t m_EntityID;
  Getter m_Get;
  Setter m_Set;
};

// A string field. Reading copies it, so the value stays valid after the component changes.
struct StringProperty {
public:
  using Getter = const char *(*)(uint64_t);
  using Setter = void (*)(uint64_t, const char *);

  StringProperty(uint64_t entityID, Getter get, Setter set) : m_EntityID(entityID), m_Get(get), m_Set(set) {}

  operator std::string() const { return str(); }

  std::string str() const {
    if (m_EntityID == 0 || !m_Get)
      return {};
    const char *s = m_Get(m_EntityID);
    return s ? std::string(s) : std::string();
  }

  StringProperty &operator=(const std::string &value) {
    if (m_EntityID != 0 && m_Set)
      m_Set(m_EntityID, value.c_str());
    return *this;
  }

  StringProperty &operator=(const char *value) { return *this = std::string(value ? value : ""); }

  StringProperty &operator+=(const std::string &value) { return *this = str() + value; }

  bool operator==(const std::string &other) const { return str() == other; }
  bool operator!=(const std::string &other) const { return str() != other; }

private:
  uint64_t m_EntityID;
  Getter m_Get;
  Setter m_Set;
};

// A texture asset reference.
struct TextureProperty {
public:
  using Getter = void (*)(uint64_t, uint64_t *);
  using Setter = void (*)(uint64_t, uint64_t *);

  TextureProperty(uint64_t entityID, Getter get, Setter set) : m_EntityID(entityID), m_Get(get), m_Set(set) {}

  operator Texture() const {
    uint64_t id = 0;
    if (m_EntityID != 0 && m_Get)
      m_Get(m_EntityID, &id);
    return Texture(id);
  }

  TextureProperty &operator=(const Texture &texture) {
    if (m_EntityID != 0 && m_Set) {
      uint64_t id = texture.GetID();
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
