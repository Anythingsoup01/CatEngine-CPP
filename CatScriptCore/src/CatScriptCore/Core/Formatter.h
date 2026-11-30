#pragma once

#include "CatScriptCore/Asset/Prefab.h"
#include "CatScriptCore/Asset/Texture.h"
#include "CatScriptCore/Scene/Component/AllComponents.h"
#include "CatScriptCore/Scene/Component/ObjectProperty.h"
#include "CatScriptCore/Scene/Component/Property.h"
#include "CatScriptCore/Types/Vector.h"

#include <concepts>
#include <format>
#include <string>
#include <string_view>
#include <type_traits>

// std::format support for every script type, so Console::Log("{}", value) prints the value:
//
//   Console::Log("{}", transform.position());         // (1.5, 2, 0)
//   Console::Log("{:.2f}", transform.scale());        // (1.00, 1.00, 1.00)   the spec applies per component
//   Console::Log("{}", label.alignment());            // Center
//   Console::Log("{}", self);                         // Player
//   Console::Log("{}", self.GetComponent<Text>());    // Text(text: "Score", fontSize: 24, ...)
//
// Properties print their current value, enums their name, objects their name, components every
// field, and a component the object doesn't have prints as Text(none).

namespace CatEngine::FormatDetail {

// A script component: has a TypeName, its entity, and lists its fields (see each component).
template <typename C>
concept Component = requires(const C &c) {
  { C::TypeName } -> std::convertible_to<const char *>;
  { c.GetEntityID() } -> std::convertible_to<uint64_t>;
};

template <typename T> struct IsStringProperty : std::false_type {};
template <> struct IsStringProperty<StringProperty> : std::true_type {};

// One field's value; strings are quoted so empty or padded text is visible.
template <typename Out, typename T> Out FormatField(Out out, const T &value) {
  if constexpr (IsStringProperty<std::remove_cvref_t<T>>::value)
    return std::format_to(out, "\"{}\"", value.str());
  else
    return std::format_to(out, "{}", value);
}

// Vectors share one formatter: the float spec ({:.2f}) is applied to each component.
template <typename V, int N> struct VectorFormatter : std::formatter<float> {
  template <typename Ctx> auto format(const V &v, Ctx &ctx) const {
    const float *components = &v.X;
    auto out = ctx.out();
    *out++ = '(';
    for (int i = 0; i < N; ++i) {
      if (i > 0) {
        *out++ = ',';
        *out++ = ' ';
      }
      ctx.advance_to(out);
      out = std::formatter<float>::format(components[i], ctx);
    }
    *out++ = ')';
    return out;
  }
};

} // namespace CatEngine::FormatDetail

// ------------------------------------------------------------------------------------------- vectors

template <>
struct std::formatter<CatEngine::Vector2> : CatEngine::FormatDetail::VectorFormatter<CatEngine::Vector2, 2> {};
template <>
struct std::formatter<CatEngine::Vector3> : CatEngine::FormatDetail::VectorFormatter<CatEngine::Vector3, 3> {};
template <>
struct std::formatter<CatEngine::Vector4> : CatEngine::FormatDetail::VectorFormatter<CatEngine::Vector4, 4> {};

// ------------------------------------------------------------------------------------------- enums

// Every script enum with a ToString(value) (the UI enums): printed by name.
template <typename E>
  requires std::is_enum_v<E> && requires(E e) {
    { ToString(e) } -> std::convertible_to<const char *>;
  }
struct std::formatter<E> : std::formatter<std::string_view> {
  template <typename Ctx> auto format(E value, Ctx &ctx) const {
    return std::formatter<std::string_view>::format(ToString(value), ctx);
  }
};

// ------------------------------------------------------------------------------------------- properties

// A property prints its current value, with the value type's spec ({:.1f} on a float property).
template <typename T> struct std::formatter<CatEngine::Property<T>> : std::formatter<T> {
  template <typename Ctx> auto format(const CatEngine::Property<T> &property, Ctx &ctx) const {
    return std::formatter<T>::format((T)property, ctx);
  }
};

template <typename V> struct std::formatter<CatEngine::VectorElement<V>> : std::formatter<float> {
  template <typename Ctx> auto format(const CatEngine::VectorElement<V> &element, Ctx &ctx) const {
    return std::formatter<float>::format((float)element, ctx);
  }
};

template <typename E> struct std::formatter<CatEngine::EnumProperty<E>> : std::formatter<E> {
  template <typename Ctx> auto format(const CatEngine::EnumProperty<E> &property, Ctx &ctx) const {
    return std::formatter<E>::format((E)property, ctx);
  }
};

template <> struct std::formatter<CatEngine::StringProperty> : std::formatter<std::string_view> {
  template <typename Ctx> auto format(const CatEngine::StringProperty &property, Ctx &ctx) const {
    const std::string value = property.str();
    return std::formatter<std::string_view>::format(value, ctx);
  }
};

// ------------------------------------------------------------------------------------------- objects and assets

// An object prints its name (or its ID if it has none); a null object prints (none).
template <> struct std::formatter<CatEngine::Object> : std::formatter<std::string_view> {
  template <typename Ctx> auto format(const CatEngine::Object &object, Ctx &ctx) const {
    const uint64_t id = (uint64_t)object;
    std::string label = id == 0 ? std::string("(none)") : object.GetName();
    if (label.empty())
      label = "Object#" + std::to_string(id);
    return std::formatter<std::string_view>::format(label, ctx);
  }
};

template <> struct std::formatter<CatEngine::ObjectProperty> : std::formatter<CatEngine::Object> {
  template <typename Ctx> auto format(const CatEngine::ObjectProperty &property, Ctx &ctx) const {
    return std::formatter<CatEngine::Object>::format((CatEngine::Object)property, ctx);
  }
};

template <> struct std::formatter<CatEngine::Texture> : std::formatter<std::string_view> {
  template <typename Ctx> auto format(const CatEngine::Texture &texture, Ctx &ctx) const {
    const std::string label =
        texture.GetID() == 0 ? std::string("(none)") : "Texture#" + std::to_string(texture.GetID());
    return std::formatter<std::string_view>::format(label, ctx);
  }
};

template <> struct std::formatter<CatEngine::TextureProperty> : std::formatter<CatEngine::Texture> {
  template <typename Ctx> auto format(const CatEngine::TextureProperty &property, Ctx &ctx) const {
    return std::formatter<CatEngine::Texture>::format((CatEngine::Texture)property, ctx);
  }
};

template <> struct std::formatter<CatEngine::Prefab> : std::formatter<std::string_view> {
  template <typename Ctx> auto format(const CatEngine::Prefab &prefab, Ctx &ctx) const {
    const std::string label =
        prefab.GetAssetID() == 0 ? std::string("(none)") : "Prefab#" + std::to_string(prefab.GetAssetID());
    return std::formatter<std::string_view>::format(label, ctx);
  }
};

// ------------------------------------------------------------------------------------------- components

// Every component: TypeName(field: value, ...). Components with no readable fields (Rigidbody2D,
// Relationship, Script) print the object they're on.
template <CatEngine::FormatDetail::Component C> struct std::formatter<C> {
  constexpr auto parse(std::format_parse_context &ctx) {
    auto it = ctx.begin();
    if (it != ctx.end() && *it != '}')
      throw std::format_error("components take no format spec: use \"{}\"");
    return it;
  }

  template <typename Ctx> auto format(const C &component, Ctx &ctx) const {
    auto out = std::format_to(ctx.out(), "{}(", C::TypeName);
    if (component.GetEntityID() == 0)
      return std::format_to(out, "none)");
    bool any = false;
    component.ForEachField([&](const char *name, const auto &value) {
      out = std::format_to(out, "{}{}: ", any ? ", " : "", name);
      out = CatEngine::FormatDetail::FormatField(out, value);
      any = true;
    });
    if (!any)
      out = std::format_to(out, "{}", CatEngine::Object(component.GetEntityID()));
    *out++ = ')';
    return out;
  }
};

// ------------------------------------------------------------------------------------------- tag / layer

template <> struct std::formatter<CatEngine::Layer> : std::formatter<std::string_view> {
  template <typename Ctx> auto format(const CatEngine::Layer &layer, Ctx &ctx) const {
    const char *layerName = static_cast<const char *>(layer);
    return std::formatter<std::string_view>::format(layerName ? layerName : "(null)", ctx);
  }
};

template <> struct std::formatter<CatEngine::Tag> : std::formatter<std::string_view> {
  template <typename Ctx> auto format(const CatEngine::Tag &tag, Ctx &ctx) const {
    const char *tagName = static_cast<const char *>(tag);
    return std::formatter<std::string_view>::format(tagName ? tagName : "(null)", ctx);
  }
};
