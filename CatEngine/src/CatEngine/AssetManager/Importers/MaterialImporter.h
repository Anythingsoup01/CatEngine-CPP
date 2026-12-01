#pragma once

#include "CatEngine/AssetManager/Asset.h"
#include "CatEngine/Renderer/Material.h"

namespace CatEngine {

class MaterialImporter {
public:
  static Ref<Material> ImportMaterial(AssetHandle handle, Asset::MetaData &metaData);
  static Ref<Material> ConstImportMaterial(AssetHandle handle, const Asset::MetaData &metaData);
};

} // namespace CatEngine
