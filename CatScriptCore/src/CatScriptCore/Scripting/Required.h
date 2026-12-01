#pragma once

#include "CatScriptCore/Scene/Component/Object.h"

#include <type_traits>

// ---------------------------------------------------------------------------------------------
// Required(...): in a script class's body, the components and scripts every object with the
// script must also have.
//
//   (in a script class, deriving from Object)
//     Required(Rigidbody3D, CapsuleCollider3D, PlayerHealth);
//
// The editor adds whichever are missing (when the script is added, and whenever the scripts
// are rebuilt), and won't let them be removed while a script on the object requires them.
// Remove the script, or the name from Required, and they can be removed again. Each name must
// be a component (Rigidbody3D, Camera...) or a script class (whose header is included).
// ---------------------------------------------------------------------------------------------

namespace CatEngine::Detail {

template <typename T>
concept RequirableType = requires { T::TypeName; } || std::is_base_of_v<Object, T>;

template <typename... T>
inline constexpr bool AllRequirable = (RequirableType<T> && ...);

} // namespace CatEngine::Detail

#define Required(...)                                                                                                  \
  static_assert(::CatEngine::Detail::AllRequirable<__VA_ARGS__>,                                                       \
                "Required(...) takes components (Rigidbody3D, Camera...) and script classes")
