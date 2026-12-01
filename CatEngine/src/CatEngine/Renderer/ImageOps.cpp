#include "cepch.h" // IWYU pragma: keep

#include "ImageOps.h"

#include <stb_image.h>
#include <stb_image_write.h>

namespace CatEngine::ImageOps {

Image Image::Make(uint32_t width, uint32_t height, glm::u8vec4 fill) {
  Image image;
  image.Width = width;
  image.Height = height;
  image.Pixels.resize((size_t)width * height * 4);
  for (size_t i = 0; i < (size_t)width * height; ++i)
    std::memcpy(&image.Pixels[i * 4], &fill, 4);
  return image;
}

bool Load(const std::filesystem::path &path, Image &image, bool bottomFirst) {
  CE_PROFILE_FUNCTION();
  int w = 0, h = 0, n = 0;
  stbi_set_flip_vertically_on_load(bottomFirst ? 1 : 0);
  stbi_uc *data = stbi_load(path.string().c_str(), &w, &h, &n, 4);
  stbi_set_flip_vertically_on_load(0);
  if (!data)
    return false;
  image.Width = (uint32_t)w;
  image.Height = (uint32_t)h;
  image.Pixels.assign(data, data + (size_t)w * h * 4);
  stbi_image_free(data);
  return true;
}

bool SavePNG(const std::filesystem::path &path, const Image &image, bool bottomFirst) {
  CE_PROFILE_FUNCTION();
  if (image.Empty())
    return false;
  stbi_flip_vertically_on_write(bottomFirst ? 1 : 0);
  const bool ok = stbi_write_png(path.string().c_str(), (int)image.Width, (int)image.Height, 4, image.Pixels.data(),
                                 (int)image.Width * 4) != 0;
  stbi_flip_vertically_on_write(0);
  return ok;
}

std::vector<uint8_t> EncodePNG(const uint8_t *pixels, uint32_t width, uint32_t height, int channels) {
  CE_PROFILE_FUNCTION();
  std::vector<uint8_t> out;
  stbi_flip_vertically_on_write(0);
  auto append = [](void *context, void *data, int size) {
    auto *bytes = static_cast<std::vector<uint8_t> *>(context);
    bytes->insert(bytes->end(), (const uint8_t *)data, (const uint8_t *)data + size);
  };
  if (!stbi_write_png_to_func(append, &out, (int)width, (int)height, channels, pixels, (int)width * channels))
    out.clear();
  return out;
}

bool DecodePNG(const uint8_t *data, size_t size, int channels, std::vector<uint8_t> &pixels, uint32_t &width, uint32_t &height) {
  CE_PROFILE_FUNCTION();
  int w = 0, h = 0, n = 0;
  stbi_set_flip_vertically_on_load(0);
  stbi_uc *decoded = stbi_load_from_memory(data, (int)size, &w, &h, &n, channels);
  if (!decoded)
    return false;
  width = (uint32_t)w;
  height = (uint32_t)h;
  pixels.assign(decoded, decoded + (size_t)w * h * channels);
  stbi_image_free(decoded);
  return true;
}

std::vector<float> Luminance(const Image &image) {
  std::vector<float> out((size_t)image.Width * image.Height);
  for (size_t i = 0; i < out.size(); ++i) {
    const uint8_t *p = &image.Pixels[i * 4];
    out[i] = (0.2126f * p[0] + 0.7152f * p[1] + 0.0722f * p[2]) / 255.0f;
  }
  return out;
}

void HeightToNormal(const float *heights, uint32_t width, uint32_t height, float strength, bool wrap, uint8_t *out,
                    const uint8_t *covered, int x0, int y0, int x1, int y1) {
  CE_PROFILE_FUNCTION();
  if (x1 < 0)
    x1 = (int)width - 1;
  if (y1 < 0)
    y1 = (int)height - 1;
  x0 = std::max(x0, 0);
  y0 = std::max(y0, 0);
  x1 = std::min(x1, (int)width - 1);
  y1 = std::min(y1, (int)height - 1);
  // Slopes per pixel, scaled so the same strength looks the same at any resolution.
  const float scale = strength * (float)std::max(width, height) * 0.01f;
  auto sample = [&](int x, int y, int cx, int cy) {
    if (wrap) {
      x = (x % (int)width + (int)width) % (int)width;
      y = (y % (int)height + (int)height) % (int)height;
    } else if (x < 0 || y < 0 || x >= (int)width || y >= (int)height) {
      x = cx;
      y = cy;
    }
    if (covered && !covered[(size_t)y * width + x])
      return heights[(size_t)cy * width + cx];
    return heights[(size_t)y * width + x];
  };
  for (int y = y0; y <= y1; ++y)
    for (int x = x0; x <= x1; ++x) {
      const size_t i = (size_t)y * width + x;
      if (covered && !covered[i])
        continue;
      const float dx = (sample(x + 1, y, x, y) - sample(x - 1, y, x, y)) * 0.5f;
      const float dy = (sample(x, y + 1, x, y) - sample(x, y - 1, x, y)) * 0.5f;
      const glm::vec3 n = glm::normalize(glm::vec3(-dx * scale, -dy * scale, 1.0f));
      out[i * 4 + 0] = (uint8_t)std::lround((n.x * 0.5f + 0.5f) * 255.0f);
      out[i * 4 + 1] = (uint8_t)std::lround((n.y * 0.5f + 0.5f) * 255.0f);
      out[i * 4 + 2] = (uint8_t)std::lround((n.z * 0.5f + 0.5f) * 255.0f);
      out[i * 4 + 3] = 255;
    }
}

Image Shrink(const Image &image, uint32_t maxSide) {
  CE_PROFILE_FUNCTION();
  const uint32_t longest = std::max(image.Width, image.Height);
  if (longest <= maxSide || image.Empty())
    return image;
  const float scale = (float)longest / (float)maxSide;
  Image out = Image::Make(std::max(1u, (uint32_t)(image.Width / scale)), std::max(1u, (uint32_t)(image.Height / scale)));
  for (uint32_t y = 0; y < out.Height; ++y)
    for (uint32_t x = 0; x < out.Width; ++x) {
      const uint32_t x0 = (uint32_t)(x * scale), x1 = std::max(x0 + 1, std::min(image.Width, (uint32_t)((x + 1) * scale)));
      const uint32_t y0 = (uint32_t)(y * scale), y1 = std::max(y0 + 1, std::min(image.Height, (uint32_t)((y + 1) * scale)));
      uint32_t sum[4] = {0, 0, 0, 0};
      for (uint32_t sy = y0; sy < y1; ++sy)
        for (uint32_t sx = x0; sx < x1; ++sx)
          for (int c = 0; c < 4; ++c)
            sum[c] += image.At(sx, sy)[c];
      const uint32_t n = (x1 - x0) * (y1 - y0);
      for (int c = 0; c < 4; ++c)
        out.At(x, y)[c] = (uint8_t)(sum[c] / n);
    }
  return out;
}

std::vector<float> Blur(const std::vector<float> &values, uint32_t width, uint32_t height, int radius, bool wrap) {
  CE_PROFILE_FUNCTION();
  if (radius <= 0 || values.empty())
    return values;
  std::vector<float> a = values, b(values.size());
  auto pass = [&](const std::vector<float> &from, std::vector<float> &to, bool horizontal) {
    const int length = horizontal ? (int)width : (int)height, lines = horizontal ? (int)height : (int)width;
    for (int line = 0; line < lines; ++line) {
      auto at = [&](int k) -> float {
        if (wrap)
          k = (k % length + length) % length;
        else
          k = std::clamp(k, 0, length - 1);
        return horizontal ? from[(size_t)line * width + k] : from[(size_t)k * width + line];
      };
      float sum = 0.0f;
      for (int k = -radius; k <= radius; ++k)
        sum += at(k);
      for (int k = 0; k < length; ++k) {
        (horizontal ? to[(size_t)line * width + k] : to[(size_t)k * width + line]) = sum / (float)(2 * radius + 1);
        sum += at(k + radius + 1) - at(k - radius);
      }
    }
  };
  for (int i = 0; i < 3; ++i) {
    pass(a, b, true);
    pass(b, a, false);
  }
  return a;
}

} // namespace CatEngine::ImageOps
