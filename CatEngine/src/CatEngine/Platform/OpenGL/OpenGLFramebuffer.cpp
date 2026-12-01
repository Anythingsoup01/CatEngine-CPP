#include "cepch.h" // IWYU pragma: keep

#include "OpenGLFramebuffer.h"

#include "CatEngine/Renderer/RenderCommand.h"

#include <glad/glad.h>

namespace CatEngine {

static const uint32_t s_MaxFramebufferSize = 8192;

namespace FramebufferUtils {

static GLenum TextureTarget(bool multisampled) {
  CE_PROFILE_FUNCTION();
  return multisampled ? GL_TEXTURE_2D_MULTISAMPLE : GL_TEXTURE_2D;
}

static void CreateTextures(bool multisampled, uint32_t *outID, uint32_t count) {
  CE_PROFILE_FUNCTION();
  glCreateTextures(TextureTarget(multisampled), count, outID);
}

static void BindTexture(bool multisampled, uint32_t id) {
  CE_PROFILE_FUNCTION();
  glBindTexture(TextureTarget(multisampled), id);
}

static void AttachColorTexture(uint32_t id, int samples, GLenum internalFormat,
                               GLenum format, uint32_t width, uint32_t height,
                               int index) {
  CE_PROFILE_FUNCTION();
  bool multisampled = samples > 1;
  if (multisampled) {
    glTexImage2DMultisample(GL_TEXTURE_2D_MULTISAMPLE, samples, internalFormat,
                            width, height, GL_FALSE);
  } else {
    glTexImage2D(GL_TEXTURE_2D, 0, internalFormat, width, height, 0, format,
                 GL_UNSIGNED_BYTE, nullptr);

    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  }

  glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0 + index,
                         TextureTarget(multisampled), id, 0);
}

static void AttachDepthTexture(uint32_t id, int samples, GLenum format,
                               GLenum attachmentType, uint32_t width,
                               uint32_t height) {
  CE_PROFILE_FUNCTION();
  bool multisampled = samples > 1;
  if (multisampled) {
    glTexImage2DMultisample(GL_TEXTURE_2D_MULTISAMPLE, samples, format, width,
                            height, GL_FALSE);
  } else {
    glTexStorage2D(GL_TEXTURE_2D, 1, format, width, height);

    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  }

  glFramebufferTexture2D(GL_FRAMEBUFFER, attachmentType,
                         TextureTarget(multisampled), id, 0);
}

static bool IsDepthFormat(FramebufferTextureFormat format) {
  CE_PROFILE_FUNCTION();
  switch (format) {
  case FramebufferTextureFormat::DEPTH24STENCIL8:
    return true;
  default:
    return false;
  }
}

static GLenum CatEngineFBTextureFormatToGL(FramebufferTextureFormat format) {
  CE_PROFILE_FUNCTION();
  switch (format) {
  case FramebufferTextureFormat::RGBA8:
    return GL_RGBA8;
  case FramebufferTextureFormat::RED_INTEGER:
    return GL_RED_INTEGER;
  default:
    CE_API_CHECK(false, "Invalid Format!");
    return 0;
  }
}

} // namespace FramebufferUtils

OpenGLFramebuffer::OpenGLFramebuffer(const FramebufferSpecification &spec)
    : m_Specification(spec) {
  CE_PROFILE_FUNCTION();
  for (auto spec : m_Specification.Attachments.Attachments) {
    if (!FramebufferUtils::IsDepthFormat(spec.TextureFormat))
      m_ColorAttachmentSpecifications.emplace_back(spec);
    else
      m_DepthAttachmentSpecification = spec;
  }

  Invalidate();
}

OpenGLFramebuffer::~OpenGLFramebuffer() {
  CE_PROFILE_FUNCTION();
  glDeleteFramebuffers(1, &m_RendererID);
  glDeleteTextures((GLsizei)m_ColorAttachments.size(),
                   m_ColorAttachments.data());
  glDeleteTextures(1, &m_DepthAttachment);
}

void OpenGLFramebuffer::Invalidate() {
  CE_PROFILE_FUNCTION();
  if (m_RendererID) {
    glDeleteFramebuffers(1, &m_RendererID);
    glDeleteTextures((GLsizei)m_ColorAttachments.size(),
                     m_ColorAttachments.data());
    glDeleteTextures(1, &m_DepthAttachment);

    m_ColorAttachments.clear();
    m_DepthAttachment = 0;
  }

  glCreateFramebuffers(1, &m_RendererID);
  glBindFramebuffer(GL_FRAMEBUFFER, m_RendererID);

  bool multisample = m_Specification.Samples > 1;

  // Attachments
  if (m_ColorAttachmentSpecifications.size()) {
    m_ColorAttachments.resize(m_ColorAttachmentSpecifications.size());
    FramebufferUtils::CreateTextures(multisample, m_ColorAttachments.data(),
                                     (uint32_t)m_ColorAttachments.size());

    for (size_t i = 0; i < m_ColorAttachments.size(); i++) {
      FramebufferUtils::BindTexture(multisample, m_ColorAttachments[i]);
      switch (m_ColorAttachmentSpecifications[i].TextureFormat) {
      case FramebufferTextureFormat::RGBA8:
        FramebufferUtils::AttachColorTexture(
            m_ColorAttachments[i], m_Specification.Samples, GL_RGBA8, GL_RGBA,
            m_Specification.Width, m_Specification.Height, (int)i);
        break;
      case FramebufferTextureFormat::RED_INTEGER:
        FramebufferUtils::AttachColorTexture(
            m_ColorAttachments[i], m_Specification.Samples, GL_R32I,
            GL_RED_INTEGER, m_Specification.Width, m_Specification.Height,
            (int)i);
        break;
      default:
        CE_API_CHECK(false, "ONLY COLOR ATTACHEMTS REQUIRED!");
      }
    }
  }

  if (m_DepthAttachmentSpecification.TextureFormat !=
      FramebufferTextureFormat::None) {
    FramebufferUtils::CreateTextures(multisample, &m_DepthAttachment, 1);
    FramebufferUtils::BindTexture(multisample, m_DepthAttachment);
    switch (m_DepthAttachmentSpecification.TextureFormat) {
    case FramebufferTextureFormat::DEPTH24STENCIL8:
      FramebufferUtils::AttachDepthTexture(
          m_DepthAttachment, m_Specification.Samples, GL_DEPTH24_STENCIL8,
          GL_DEPTH_STENCIL_ATTACHMENT, m_Specification.Width,
          m_Specification.Height);
      break;
    default:
      CE_API_CHECK(false, "ONLY DEPTH STENCILS REQUIRED!");
      break;
    }
  }

  if (m_ColorAttachments.size() > 1) {
    CE_ASSERT(m_ColorAttachments.size() <= 4);
    GLenum buffers[4] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1,
                         GL_COLOR_ATTACHMENT2, GL_COLOR_ATTACHMENT3};
    glDrawBuffers((GLsizei)m_ColorAttachments.size(), buffers);
  } else if (m_ColorAttachments.empty()) {
    // Only depth-pass
    glDrawBuffer(GL_NONE);
  }

  CE_API_CHECK(glCheckFramebufferStatus(GL_FRAMEBUFFER) ==
                    GL_FRAMEBUFFER_COMPLETE,
                "Framebuffer is incomplete!");

  glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void OpenGLFramebuffer::Bind() {
  CE_PROFILE_FUNCTION();
  glBindFramebuffer(GL_FRAMEBUFFER, m_RendererID);
  glViewport(0, 0, m_Specification.Width, m_Specification.Height);
  s_Bound = this;
  RenderCommand::NoteViewport(0, 0, m_Specification.Width, m_Specification.Height);
}

void OpenGLFramebuffer::Unbind() {
  CE_PROFILE_FUNCTION();
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  if (s_Bound == this)
    s_Bound = nullptr;
}

void OpenGLFramebuffer::BindColorAttachmentTexture(uint32_t index, uint32_t slot) {
  CE_PROFILE_FUNCTION();
  if (index < m_ColorAttachments.size())
    glBindTextureUnit(slot, m_ColorAttachments[index]);
}

void OpenGLFramebuffer::Resize(uint32_t width, uint32_t height) {
  CE_PROFILE_FUNCTION();
  if (width == 0 || height == 0 || width > s_MaxFramebufferSize ||
      height > s_MaxFramebufferSize) {
    CE_API_WARN("Attempted to rezize framebuffer to {0}, {1}", width, height);
    return;
  }
  m_Specification.Width = width;
  m_Specification.Height = height;

  Invalidate();
}

int OpenGLFramebuffer::ReadPixel(uint32_t attachmentIndex, int x, int y) {
  CE_PROFILE_FUNCTION();
  CE_ASSERT(attachmentIndex < m_ColorAttachments.size());

  glReadBuffer(GL_COLOR_ATTACHMENT0 + attachmentIndex);
  int pixelData;
  glReadPixels(x, y, 1, 1, GL_RED_INTEGER, GL_INT, &pixelData);
  return pixelData;
}

void OpenGLFramebuffer::ReadColorPixels(uint32_t attachmentIndex, std::vector<uint8_t> &rgba) {
  CE_PROFILE_FUNCTION();
  CE_API_CHECK(attachmentIndex < m_ColorAttachments.size(), "No colour attachment {}", attachmentIndex);
  if (attachmentIndex >= m_ColorAttachments.size())
    return;
  rgba.resize((size_t)m_Specification.Width * m_Specification.Height * 4);
  glReadBuffer(GL_COLOR_ATTACHMENT0 + attachmentIndex);
  glPixelStorei(GL_PACK_ALIGNMENT, 1);
  glReadPixels(0, 0, m_Specification.Width, m_Specification.Height, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
}

void OpenGLFramebuffer::ClearAttachment(uint32_t attachmentIndex, int value) {
  CE_PROFILE_FUNCTION();
  CE_ASSERT(attachmentIndex < m_ColorAttachments.size());

  auto &spec = m_ColorAttachmentSpecifications[attachmentIndex];
  glClearTexImage(
      m_ColorAttachments[attachmentIndex], 0,
      FramebufferUtils::CatEngineFBTextureFormatToGL(spec.TextureFormat),
      GL_INT, &value);
}

} // namespace CatEngine
