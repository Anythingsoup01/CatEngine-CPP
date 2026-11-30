#pragma once

#include "CatEngine/AssetManager/Asset.h"
#include "CatEngine/Renderer/Texture.h"

namespace CatEngine {

// Rendered preview images for assets that have no image of their own (prefabs now, meshes
// later). Each is drawn offscreen once, kept in memory, and cached on disk in the project's
// hidden <Assets>/.cache/thumbnails folder (the Asset Browser skips dot-folders), keyed by the
// asset's source file time so an edit re-renders it.
class ThumbnailCache {
public:
  static constexpr uint32_t kSize = 128; // pixels, square

  // Draws the asset into the bound (kSize x kSize, cleared) framebuffer. False = nothing to show.
  using RenderFn = std::function<bool(AssetHandle)>;
  static void RegisterRenderer(AssetType type, RenderFn fn);

  // The thumbnail, or null while it hasn't been rendered yet (a stale one is returned while a
  // fresh one is pending).
  static Ref<Texture2D> Get(AssetHandle handle);

  // Renders at most one pending thumbnail. Call once per frame, outside any BeginScene.
  static void Update();

  static void Clear(); // e.g. when the project changes
};

} // namespace CatEngine
