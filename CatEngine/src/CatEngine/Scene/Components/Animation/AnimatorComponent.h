#pragma once

#include "CatEngine/AssetManager/Asset.h"

namespace CatEngine {

// Plays an Animator Controller on this object (and its children, by name) while the game runs.
struct AnimatorComponent {
  AssetHandle Controller = 0;
  float Speed = 1.0f;
  bool EditDirty = false;
  bool PrefabDirty = false;
};

} // namespace CatEngine
