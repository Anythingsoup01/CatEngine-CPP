#pragma once

#include "CatScriptCore/InternalCalls/InternalCalls.h"

#include <cstdint>
namespace CatEngine {

struct Texture {
protected:
  uint64_t m_AssetID = 0;
public:
  Texture() = default;
  Texture(const uint64_t &assetID)
    : m_AssetID(assetID) {}

  const uint64_t &GetID() const { return m_AssetID; }
};

// A texture a script fills with its own pixels (a web page, a video frame, a drawing), for
// anything that takes a Texture: a UI panel's texture(), say. RGBA, 4 bytes a pixel, rows top
// first. Released with Release() (or when play stops).
struct DynamicTexture : Texture {
  DynamicTexture() = default;
  static DynamicTexture Create(uint32_t width, uint32_t height) {
    DynamicTexture t;
    t.m_AssetID = DynamicTexture_Create ? DynamicTexture_Create(width, height) : 0;
    t.m_Width = t.m_AssetID ? width : 0;
    t.m_Height = t.m_AssetID ? height : 0;
    return t;
  }
  explicit operator bool() const { return m_AssetID != 0; }
  uint32_t GetWidth() const { return m_Width; }
  uint32_t GetHeight() const { return m_Height; }
  // The whole texture: width * height * 4 bytes.
  bool SetPixels(const void *rgba, uint64_t bytes) const {
    return m_AssetID && DynamicTexture_SetPixels && DynamicTexture_SetPixels(m_AssetID, rgba, bytes);
  }
  // A new size (its pixels are lost until the next SetPixels).
  bool Resize(uint32_t width, uint32_t height) {
    if (!m_AssetID || !DynamicTexture_Resize || !DynamicTexture_Resize(m_AssetID, width, height))
      return false;
    m_Width = width;
    m_Height = height;
    return true;
  }
  void Release() {
    if (m_AssetID && DynamicTexture_Release)
      DynamicTexture_Release(m_AssetID);
    m_AssetID = 0;
    m_Width = m_Height = 0;
  }

private:
  uint32_t m_Width = 0, m_Height = 0;
};

}
