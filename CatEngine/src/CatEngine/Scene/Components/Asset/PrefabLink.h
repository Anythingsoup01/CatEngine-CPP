#pragma once

#include "CatEngine/AssetManager/Asset.h"
#include "CatEngine/Core/UUID.h"

namespace CatEngine {

struct PrefabLinkComponent {
  AssetHandle PrefabID = 0;
  bool PrefabDirty = false;

  uint32_t LastKnownVersion = 0;

  std::vector<std::string> DeletedEntities;

  PrefabLinkComponent() = default;
  PrefabLinkComponent(AssetHandle prefabID, UUID sourceEntityID, uint32_t lastKnownVersion)
    : PrefabID(prefabID), LastKnownVersion(lastKnownVersion) {}
};

}
