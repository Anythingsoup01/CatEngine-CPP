#pragma once

#include "CatEngine/AssetManager/Asset.h"
#include "CatEngine/AssetManager/Assets/Fonts/Fonts.h"

namespace CatEngine {

class FontImporter {
public:
  static Ref<Font> ImportFont(AssetHandle handle, Asset::MetaData &metaData);
  static Ref<Font> ConstImportFont(AssetHandle handle, const Asset::MetaData &metaData);
};

} // namespace CatEngine
