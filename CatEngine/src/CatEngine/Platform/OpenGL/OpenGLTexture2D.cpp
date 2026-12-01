#include "cepch.h" // IWYU pragma: keep

#include "OpenGLTexture2D.h"

#include "CatEngine/Renderer/Texture.h"

namespace CatEngine {
namespace OpenGLTextureUtils {
static GLenum ImageFormatToGLDataFormat(ImageFormat format) {
  CE_PROFILE_FUNCTION();
  switch (format) {
    case ImageFormat::R8:
      return GL_R8;
    case ImageFormat::RGB8:
      return GL_RGB;
    case ImageFormat::RGBA8:
      return GL_RGBA;
    default:
      break;
  }

  CE_API_CHECK(false, "Image Format Not Supported!");
  return 0;
}

static GLenum ImageFormatToGLInternalFormat(ImageFormat format) {
  CE_PROFILE_FUNCTION();
  switch (format) {
    case ImageFormat::RGB8:
      return GL_RGB8;
    case ImageFormat::RGBA8:
      return GL_RGBA8;
    default:
      break;
  }

  CE_API_CHECK(false, "Image Format Not Supported!");
  return 0;
}

static ImageFormat GLInternalFormatToImageFormat(GLenum type) {
  CE_PROFILE_FUNCTION();
  switch (type) {
    case GL_RGB8:
      return ImageFormat::RGB8;
    case GL_RGBA8:
      return ImageFormat::RGBA8;
    default:
      break;
  }

  CE_API_CHECK(false, "GL Image Format Not Supported!");
  return ImageFormat::NONE;
}

static GLenum
TextureParameterToOpenGLTextureParameter(const TextureParameter &param) {
  CE_PROFILE_FUNCTION();
  switch (param) {
  case TextureParameter::Linear:
    return GL_LINEAR;
  case TextureParameter::Nearest:
    return GL_NEAREST;
  default:
    break;
  }

  // Reported, but never passed on as 0: glTexParameter rejects it with GL_INVALID_ENUM.
  CE_API_CHECK(false, "Texture filter not set or not supported; using Linear");
  return GL_LINEAR;
}

static GLenum
TextureWrapToOpenGLTextureParameter(const TextureWrapParameter &param) {
  CE_PROFILE_FUNCTION();
  switch (param) {
  case TextureWrapParameter::Repeat:
    return GL_REPEAT;
  case TextureWrapParameter::MirroredRepeat:
    return GL_MIRRORED_REPEAT;
  case TextureWrapParameter::ClampToEdge:
    return GL_CLAMP_TO_EDGE;
  case TextureWrapParameter::ClampToBorders:
    return GL_CLAMP_TO_BORDER;
  default:
    break;
  }

  CE_API_CHECK(false, "Texture wrap mode not set or not supported; using Clamp To Edge");
  return GL_CLAMP_TO_EDGE;
}
} // namespace OpenGLTextureUtils

OpenGLTexture2D::OpenGLTexture2D(const TextureSpecification &specification,
                                 Buffer data)
    : m_Specification(specification) {
  CE_PROFILE_FUNCTION();

  m_IsLoaded = true;

  m_InternalFormat =
      OpenGLTextureUtils::ImageFormatToGLInternalFormat(m_Specification.Format);
  m_DataFormat =
      OpenGLTextureUtils::ImageFormatToGLDataFormat(m_Specification.Format);

  glCreateTextures(GL_TEXTURE_2D, 1, &m_RendererID);
  glTextureStorage2D(m_RendererID, 1, m_InternalFormat, m_Specification.Width,
                     m_Specification.Height);

  glTextureParameteri(
      m_RendererID, GL_TEXTURE_MIN_FILTER,
      OpenGLTextureUtils::TextureParameterToOpenGLTextureParameter(
          specification.MinFilter));
  glTextureParameteri(
      m_RendererID, GL_TEXTURE_MAG_FILTER,
      OpenGLTextureUtils::TextureParameterToOpenGLTextureParameter(
          specification.MagFilter));

  glTextureParameteri(m_RendererID, GL_TEXTURE_WRAP_S,
                      OpenGLTextureUtils::TextureWrapToOpenGLTextureParameter(
                          specification.WrapOption));
  glTextureParameteri(m_RendererID, GL_TEXTURE_WRAP_T,
                      OpenGLTextureUtils::TextureWrapToOpenGLTextureParameter(
                          specification.WrapOption));

  if (data)
    SetData(data);
}

void OpenGLTexture2D::SetData(Buffer data) {
  CE_PROFILE_FUNCTION();
  uint32_t bpc = m_Specification.Format == ImageFormat::RGBA8 ? 4 : 3;
  // A short buffer would have the GPU read past its end, so skip the upload instead.
  const uint64_t expected = (uint64_t)m_Specification.Width * m_Specification.Height * bpc;
  CE_API_CHECK(data.Size == expected, "Texture data is {} bytes, expected {} ({}x{}); upload skipped", data.Size,
               expected, m_Specification.Width, m_Specification.Height);
  if (data.Size != expected)
    return;
  glTextureSubImage2D(m_RendererID, 0, 0, 0, m_Specification.Width,
                      m_Specification.Height, m_DataFormat, GL_UNSIGNED_BYTE,
                      data.Data);
}

void OpenGLTexture2D::RecreateTextureWithNewSpecification(
    const TextureSpecification &spec, Buffer data) {
  CE_PROFILE_FUNCTION();

  m_IsLoaded = true;

  m_InternalFormat =
      OpenGLTextureUtils::ImageFormatToGLInternalFormat(m_Specification.Format);
  m_DataFormat =
      OpenGLTextureUtils::ImageFormatToGLDataFormat(m_Specification.Format);

  glCreateTextures(GL_TEXTURE_2D, 1, &m_RendererID);
  glTextureStorage2D(m_RendererID, 1, m_InternalFormat, m_Specification.Width,
                     m_Specification.Height);

  glTextureParameteri(
      m_RendererID, GL_TEXTURE_MIN_FILTER,
      OpenGLTextureUtils::TextureParameterToOpenGLTextureParameter(
          spec.MinFilter));
  glTextureParameteri(
      m_RendererID, GL_TEXTURE_MAG_FILTER,
      OpenGLTextureUtils::TextureParameterToOpenGLTextureParameter(
          spec.MagFilter));

  glTextureParameteri(
      m_RendererID, GL_TEXTURE_WRAP_S,
      OpenGLTextureUtils::TextureWrapToOpenGLTextureParameter(spec.WrapOption));
  glTextureParameteri(
      m_RendererID, GL_TEXTURE_WRAP_T,
      OpenGLTextureUtils::TextureWrapToOpenGLTextureParameter(spec.WrapOption));

  if (data)
    SetData(data);
}

OpenGLTexture2D::~OpenGLTexture2D() {
  CE_PROFILE_FUNCTION();
  glDeleteTextures(1, &m_RendererID);
}

void OpenGLTexture2D::Bind(uint32_t slot) const {
  CE_PROFILE_FUNCTION();
  glBindTextureUnit(slot, m_RendererID);
}
} // namespace CatEngine
