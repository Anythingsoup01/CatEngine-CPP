#pragma once

#include "CatEngine/AssetManager/Asset.h"
#include "CatEngine/Renderer/Framebuffer.h"

namespace CatEngine {

class Material;

// ---------------------------------------------------------------------------------------------
// Editing a Material: what the Inspector shows for one, and the Shader Editor's material mode.
// ---------------------------------------------------------------------------------------------
namespace MaterialUI {

enum class PreviewShape : int { Sphere = 0, Cube, Plane };

// `material` on a shape, lit from the upper left, into `target` (made or resized to `size`). Yaw 0
// faces the middle of its textures.
void RenderPreview(Ref<Framebuffer> &target, const Material &material, uint32_t size, PreviewShape shape = PreviewShape::Sphere,
                   float yaw = 0.0f, float pitch = 0.1f);

// Its settings: shader (if `showShader`), surface, maps, UVs, emission. Picking a colour
// texture brings its maps along (TextureSet). True when anything changed.
bool DrawProperties(Material &material, bool showShader = true);

// Writes `handle`'s file once edits settle (a drag or typing ended). Call every frame with
// whether DrawProperties changed it.
void SaveWhenSettled(AssetHandle handle, bool changed);

} // namespace MaterialUI
} // namespace CatEngine
