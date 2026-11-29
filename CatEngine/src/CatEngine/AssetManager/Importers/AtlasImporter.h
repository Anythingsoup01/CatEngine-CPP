#pragma once

#include "CatEngine/AssetManager/Asset.h"
#include "CatEngine/AssetManager/Assets/TextureAtlas/TextureAtlas.h"

namespace CatEngine {

class AtlasImporter {
public:
  static Ref<TextureAtlas> ImportAtlas(AssetHandle handle, Asset::MetaData &metaData);
  static Ref<TextureAtlas> ConstImportAtlas(AssetHandle handle, const Asset::MetaData &metaData);
};

}
