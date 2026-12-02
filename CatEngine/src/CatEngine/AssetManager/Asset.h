#pragma once

#include "CatEngine/Core/UUID.h"

#include "CatEngine/Types/TextureTypes.h"

namespace CatEngine {
using AssetHandle = UUID;

enum class AssetType : uint16_t {
  None = 0,
  Scene,
  Texture2D,
  TextureAtlas,
  Font,
  Prefab,
  Shader,
  Mesh,
  Material,
  AudioClip,
  AnimationClip,
  AnimatorController,
};

static std::string AssetTypeToString(AssetType type) {
  switch (type) {
    case AssetType::None:
      return "None";
    case AssetType::Texture2D:
      return "Texture2D";
    case AssetType::TextureAtlas:
      return "TextureAtlas";
    case AssetType::Font:
      return "Font";
    case AssetType::Scene:
      return "Scene";
    case AssetType::Prefab:
      return "Prefab";
    case AssetType::Shader:
      return "Shader";
    case AssetType::Mesh:
      return "Mesh";
    case AssetType::Material:
      return "Material";
    case AssetType::AudioClip:
      return "AudioClip";
    case AssetType::AnimationClip:
      return "AnimationClip";
    case AssetType::AnimatorController:
      return "AnimatorController";
  }
  return "<Invalid>";
}

static AssetType StringToAssetType(const std::string &type) {
  if (type == "None")
    return AssetType::None;
  if (type == "TextureAtlas")
    return AssetType::TextureAtlas;
  if (type == "Texture2D")
    return AssetType::Texture2D;
  if (type == "Scene")
    return AssetType::Scene;
  if (type == "Prefab")
    return AssetType::Prefab;
  if (type == "Font")
    return AssetType::Font;
  if (type == "Shader")
    return AssetType::Shader;
  if (type == "Mesh")
    return AssetType::Mesh;
  if (type == "Material")
    return AssetType::Material;
  if (type == "AudioClip")
    return AssetType::AudioClip;
  if (type == "AnimationClip")
    return AssetType::AnimationClip;
  if (type == "AnimatorController")
    return AssetType::AnimatorController;


  return AssetType::None;
}

static std::string TextureParameterToString(const TextureParameter &param) {
  switch (param) {
  case TextureParameter::Linear:
    return "Linear";
  case TextureParameter::Nearest:
    return "Nearest";
  default:
    break;
  }

  CE_API_CHECK(false, "Texture Parameter not Found!");
  return "NONE";
}

static std::string
TextureWrapParameterToString(const TextureWrapParameter &param) {
  switch (param) {
  case TextureWrapParameter::Repeat:
    return "Repeat";
  case TextureWrapParameter::MirroredRepeat:
    return "MirroredRepeat";
  case TextureWrapParameter::ClampToBorders:
    return "ClampToBorders";
  case TextureWrapParameter::ClampToEdge:
    return "ClampToEdge";
  default:
    break;
  }

  CE_API_CHECK(false, "Texture Wrap Parameter not Found!");
  return "NONE";
}

static std::string ImageFormatToString(const ImageFormat &format) {
  switch (format) {
  case ImageFormat::R8:
    return "R8";
  case ImageFormat::RGB8:
    return "RGB8";
  case ImageFormat::RGBA8:
    return "RGBA8";
  default:
    break;
  }

  CE_API_CHECK(false, "Image Format not Found!");
  return "NONE";
}

static TextureParameter StringToTextureParameter(const std::string &param) {
  if (param == "Linear")
    return TextureParameter::Linear;
  if (param == "Nearest")
    return TextureParameter::Nearest;

  CE_API_CHECK(false, "Texture Parameter not Found!");
  return TextureParameter::NONE;
}

static TextureWrapParameter
StringToTextureWrapParameter(const std::string &param) {
  if (param == "Repeat")
    return TextureWrapParameter::Repeat;
  if (param == "MirroredRepeat")
    return TextureWrapParameter::MirroredRepeat;
  if (param == "ClampToBorders")
    return TextureWrapParameter::ClampToBorders;
  if (param == "ClampToEdge")
    return TextureWrapParameter::ClampToEdge;

  CE_API_CHECK(false, "Texture Parameter not Found!");
  return TextureWrapParameter::NONE;
}

static ImageFormat StringToImageFormat(const std::string &param) {
  if (param == "R8")
    return ImageFormat::R8;
  if (param == "RGB8")
    return ImageFormat::RGB8;
  if (param == "RGBA8")
    return ImageFormat::RGBA8;

  CE_API_CHECK(false, "Texture Parameter not Found!");
  return ImageFormat::NONE;
}

class Asset {
public:
  struct MetaData {
  public:
    operator bool() const { return Type != AssetType::None; }

  public:
    std::string AssetName;
    AssetType Type = AssetType::None;
    std::filesystem::path SourceFilePath;
    std::filesystem::path FilePath;
    uint32_t Version = 0;

    // TEXTURE DATA
    TextureParameter TextureMinFilter;
    TextureParameter TextureMagFilter;
    TextureWrapParameter TextureWrap;
    ImageFormat TextureFormat;

    // Atlas Data
    AssetHandle RootTexture = 0;

    // Font data
    float FontPixelSize = 64.0f;
    int FontOversample = 2;
    int FontPadding = 2;
    int FontCharset = 0; // FontCharset enum
  };

  friend class EditorAssetManager;

public:
  const AssetHandle &GetAssetHandle() const { return m_Handle; }

  // NOT FOR EXTERNAL USE!
  // USED BY PREFABS TO COORDINATE THEIR CHILD SCENE'S ID!
  void SetAssetHandle(AssetHandle handle) { m_Handle = handle; }

  uint32_t GetVersion() const { return m_Version; }
  virtual AssetType GetType() const = 0;

  // FOR INTERNAL USE ONLY
  // USED FOR COPYING SCENES AND RETAINING A CLEAN STATE!
  void SetDirty(bool dirty) { m_AssetDirty = dirty; }

protected:
  AssetHandle m_Handle;
  uint32_t m_Version = 1;
  bool m_AssetDirty = false;
};
} // namespace CatEngine
