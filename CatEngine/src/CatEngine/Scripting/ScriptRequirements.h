#pragma once

#include "CatEngine/Scene/Components/Components.h"
#include "CatEngine/Scene/Entity.h"

#include <string>

namespace CatEngine {

class Scene;

// ---------------------------------------------------------------------------------------------
// What scripts require: Required(Rigidbody3D, PlayerHealth) in a script class's body names the
// components and scripts every object with it must have. These add whichever are missing (the
// required scripts' own requirements too), and say which script holds a component or script in
// place, so the editor won't remove it while it does. Names are the scripts' (a component's
// type without "Component": Rigidbody3D, BoxCollider3D, Camera...).
// ---------------------------------------------------------------------------------------------
namespace ScriptRequirements {

// Adds what the entity's scripts require. True if anything was added.
bool Apply(Entity entity);
// Every entity in the scene (not while it runs: its scripts' instances are live).
bool ApplyAll(Scene &scene);

// The script on `entity` that requires the component or script named `name` ("": none). A
// script doesn't count as requiring itself.
std::string RequiredBy(Entity entity, const std::string &name);

// A component's name as scripts know it (RigidBody3DComponent: "Rigidbody3D").
const std::string &ComponentName(const char *engineTypeName);
template <typename T> const std::string &ComponentName() { return ComponentName(ComponentToString<T>()); }

template <typename T> std::string RequiredBy(Entity entity) { return RequiredBy(entity, ComponentName<T>()); }

} // namespace ScriptRequirements

} // namespace CatEngine
