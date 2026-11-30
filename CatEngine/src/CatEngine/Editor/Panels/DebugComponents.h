#pragma once

#include "CatEngine/Scene/Entity.h"
#include "CatEngine/Scene/Scene.h"

namespace CatEngine {

// The inspector's debug view (the D button): instead of the component editors, each component
// in inspector order with its internals, read-only: cached world transforms, resolved camera
// views, live physics bodies, laid-out UI rects, asset handles, dirty flags, and scripts'
// private fields. `context` is the scene the entity is in (running or not).
void DrawDebugComponents(Entity entity, const Ref<Scene> &context);

} // namespace CatEngine
