#include "cepch.h" // IWYU pragma: keep

#include "AtlasSlicer.h"

#include <algorithm>
#include <cstdlib>

namespace CatEngine::AtlasSlicer {

ContentMask::ContentMask(const uint8_t *rgba, int width, int height, int threshold)
    : m_Width(std::max(width, 0)), m_Height(std::max(height, 0)), m_Mask((size_t)m_Width * m_Height, 0) {
  if (!rgba || m_Mask.empty())
    return;
  const size_t n = m_Mask.size();
  bool transparent = false;
  for (size_t i = 0; i < n && !transparent; ++i)
    transparent = rgba[i * 4 + 3] < 255;
  const uint8_t *bg = rgba; // (opaque sheets: the top-left pixel is the background)
  for (size_t i = 0; i < n; ++i) {
    const uint8_t *p = rgba + i * 4;
    if (transparent) {
      m_Mask[i] = p[3] > threshold;
    } else {
      const int diff = std::max({std::abs(p[0] - bg[0]), std::abs(p[1] - bg[1]), std::abs(p[2] - bg[2])});
      m_Mask[i] = diff > threshold;
    }
  }
}

bool ContentMask::Any(glm::ivec2 pos, glm::ivec2 size) const {
  const int x0 = std::clamp(pos.x, 0, m_Width), y0 = std::clamp(pos.y, 0, m_Height);
  const int x1 = std::clamp(pos.x + size.x, 0, m_Width), y1 = std::clamp(pos.y + size.y, 0, m_Height);
  for (int y = y0; y < y1; ++y)
    for (int x = x0; x < x1; ++x)
      if (Has(x, y))
        return true;
  return false;
}

std::vector<AtlasRegion> DetectSprites(const uint8_t *rgba, int width, int height, const SmartSliceSettings &s) {
  CE_PROFILE_FUNCTION();
  std::vector<AtlasRegion> regions;
  if (!rgba || width <= 0 || height <= 0)
    return regions;
  const ContentMask mask(rgba, width, height, s.Threshold);

  // 1. Connected pieces (8-way), as boxes.
  struct Box {
    int x0, y0, x1, y1; // inclusive
  };
  std::vector<Box> boxes;
  std::vector<uint8_t> seen((size_t)width * height, 0);
  std::vector<int> stack;
  for (int y = 0; y < height; ++y)
    for (int x = 0; x < width; ++x) {
      const size_t start = (size_t)y * width + x;
      if (seen[start] || !mask.Has(x, y))
        continue;
      Box box{x, y, x, y};
      seen[start] = 1;
      stack.assign(1, (int)start);
      while (!stack.empty()) {
        const int i = stack.back();
        stack.pop_back();
        const int px = i % width, py = i / width;
        box.x0 = std::min(box.x0, px), box.y0 = std::min(box.y0, py);
        box.x1 = std::max(box.x1, px), box.y1 = std::max(box.y1, py);
        for (int dy = -1; dy <= 1; ++dy)
          for (int dx = -1; dx <= 1; ++dx) {
            const int nx = px + dx, ny = py + dy;
            if (nx < 0 || ny < 0 || nx >= width || ny >= height)
              continue;
            const size_t ni = (size_t)ny * width + nx;
            if (!seen[ni] && mask.Has(nx, ny)) {
              seen[ni] = 1;
              stack.push_back((int)ni);
            }
          }
      }
      boxes.push_back(box);
    }

  // 2. Pieces within MergeDistance of each other: one sprite (until nothing more merges).
  const int gap = std::max(s.MergeDistance, 0);
  for (bool merged = true; merged;) {
    merged = false;
    for (size_t i = 0; i < boxes.size() && !merged; ++i)
      for (size_t j = i + 1; j < boxes.size(); ++j) {
        const Box &a = boxes[i], &b = boxes[j];
        if (a.x0 - gap <= b.x1 + 1 && b.x0 - gap <= a.x1 + 1 && a.y0 - gap <= b.y1 + 1 && b.y0 - gap <= a.y1 + 1) {
          boxes[i] = {std::min(a.x0, b.x0), std::min(a.y0, b.y0), std::max(a.x1, b.x1), std::max(a.y1, b.y1)};
          boxes.erase(boxes.begin() + (long)j);
          merged = true;
          break;
        }
      }
  }

  // 3. Specks out; padding on.
  const int pad = std::max(s.Padding, 0), minSize = std::max(s.MinSize, 1);
  std::vector<Box> kept;
  for (const Box &b : boxes) {
    if (b.x1 - b.x0 + 1 < minSize && b.y1 - b.y0 + 1 < minSize)
      continue;
    kept.push_back({std::max(b.x0 - pad, 0), std::max(b.y0 - pad, 0), std::min(b.x1 + pad, width - 1), std::min(b.y1 + pad, height - 1)});
  }

  // 4. Reading order: rows (boxes overlapping the row's first vertically), each left to right.
  std::sort(kept.begin(), kept.end(), [](const Box &a, const Box &b) { return a.y0 != b.y0 ? a.y0 < b.y0 : a.x0 < b.x0; });
  std::vector<Box> ordered;
  std::vector<bool> placed(kept.size(), false);
  for (size_t i = 0; i < kept.size(); ++i) {
    if (placed[i])
      continue;
    std::vector<Box> row;
    const int rowTop = kept[i].y0, rowBottom = kept[i].y1;
    for (size_t j = i; j < kept.size(); ++j)
      if (!placed[j] && kept[j].y0 <= rowBottom && kept[j].y1 >= rowTop) {
        row.push_back(kept[j]);
        placed[j] = true;
      }
    std::sort(row.begin(), row.end(), [](const Box &a, const Box &b) { return a.x0 < b.x0; });
    ordered.insert(ordered.end(), row.begin(), row.end());
  }

  const std::string prefix = s.Prefix.empty() ? std::string("Sprite") : s.Prefix;
  for (size_t i = 0; i < ordered.size(); ++i) {
    const Box &b = ordered[i];
    AtlasRegion r;
    r.Name = prefix + "_" + std::to_string(i);
    r.Pos = {b.x0, b.y0};
    r.Size = {b.x1 - b.x0 + 1, b.y1 - b.y0 + 1};
    regions.push_back(std::move(r));
  }
  return regions;
}

} // namespace CatEngine::AtlasSlicer
