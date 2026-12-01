#pragma once

#include <cstdint>
#include <filesystem>
#include <vector>

#include <glm/glm.hpp>

// ---------------------------------------------------------------------------------------------
// ImageOps: CPU image work for the editors that make textures (the Mesh Editor's painter, the
// Texture Editor): loading and saving RGBA8 images, and turning one map into another.
//
// Images are RGBA8, row 0 first. Which row is the top is the caller's business; normal maps
// follow OpenGL's convention (green: +V, rows going up), which is the engine's (and Blender's).
// ---------------------------------------------------------------------------------------------
namespace CatEngine::ImageOps {

struct Image {
  uint32_t Width = 0, Height = 0;
  std::vector<uint8_t> Pixels; // RGBA8

  bool Empty() const { return Width == 0 || Height == 0; }
  uint8_t *At(uint32_t x, uint32_t y) { return &Pixels[((size_t)y * Width + x) * 4]; }
  const uint8_t *At(uint32_t x, uint32_t y) const { return &Pixels[((size_t)y * Width + x) * 4]; }
  static Image Make(uint32_t width, uint32_t height, glm::u8vec4 fill = {0, 0, 0, 255});
};

// Any format stb_image reads. `bottomFirst`: row 0 is the image's bottom (as engine textures).
bool Load(const std::filesystem::path &path, Image &image, bool bottomFirst = true);
bool SavePNG(const std::filesystem::path &path, const Image &image, bool bottomFirst = true);
// PNG in memory (and back): for files that bundle images.
std::vector<uint8_t> EncodePNG(const uint8_t *pixels, uint32_t width, uint32_t height, int channels);
bool DecodePNG(const uint8_t *data, size_t size, int channels, std::vector<uint8_t> &pixels, uint32_t &width, uint32_t &height);

// 0..1 per pixel (Rec. 709 weights).
std::vector<float> Luminance(const Image &image);

// A tangent-space normal map from a height field (0..1, `width` x `height`, rows going up).
// `strength` scales the slopes (1: a height step of 1 across 1% of the image tilts 45 degrees).
// `wrap`: the image tiles (edges read across). `covered` (optional, per pixel): only those are
// computed, and a neighbour that isn't is read as the pixel itself (UV islands' edges).
void HeightToNormal(const float *height, uint32_t width, uint32_t height_, float strength, bool wrap, uint8_t *rgbaOut,
                    const uint8_t *covered = nullptr, int x0 = 0, int y0 = 0, int x1 = -1, int y1 = -1);

// A smaller copy (box-filtered) whose longer side is at most `maxSide` (the same image if it fits).
Image Shrink(const Image &image, uint32_t maxSide);

// Blurred copy of a single-channel image (box blur, `radius` pixels, run three times: close to a
// Gaussian).
std::vector<float> Blur(const std::vector<float> &values, uint32_t width, uint32_t height, int radius, bool wrap);

} // namespace CatEngine::ImageOps
