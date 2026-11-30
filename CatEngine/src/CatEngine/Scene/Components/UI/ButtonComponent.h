#pragma once

#include "CatEngine/AssetManager/Asset.h"
#include "UIEvents.h"

#include <glm/glm.hpp>

namespace CatEngine {

struct ButtonVisualComponent {
  glm::vec4 NormalColor = {1, 1, 1, 1};
  AssetHandle Texture = 0;
  AssetHandle Atlas = 0;
  std::string AtlasRegion = "";
  bool RaycastTarget = true;

  // Run at runtime by the EventSystem. OnClick also fires on Submit (Enter) when selected.
  UIButtonEvents Events;

  bool EditDirty = false;
  bool PrefabDirty = false;
};

}
