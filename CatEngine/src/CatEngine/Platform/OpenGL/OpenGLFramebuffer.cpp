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
  if (s_Bound == this)
    s_Bound = nullptr;
  Release();
}

void OpenGLFramebuffer::Release() {
  if (m_RendererID)
    glDeleteFramebuffers(1, &m_RendererID);
  if (m_ResolveID)
    glDeleteFramebuffers(1, &m_ResolveID);
  glDeleteTextures((GLsizei)m_ColorAttachments.size(), m_ColorAttachments.data());
  glDeleteTextures((GLsizei)m_MultisampleColors.size(), m_MultisampleColors.data());
  glDeleteTextures(1, &m_DepthAttachment);
  m_RendererID = m_ResolveID = m_DepthAttachment = 0;
  m_ColorAttachments.clear();
  m_MultisampleColors.clear();
  m_NeedsResolve = false;
}

namespace {

// Colour attachments of one sample count, attached to the framebuffer bound now.
void MakeColorAttachments(const std::vector<FramebufferTextureSpecification> &specs, uint32_t samples, uint32_t width,
                          uint32_t height, std::vector<uint32_t> &out) {
  const bool multisample = samples > 1;
  out.resize(specs.size());
  if (out.empty())
    return;
  FramebufferUtils::CreateTextures(multisample, out.data(), (uint32_t)out.size());
  for (size_t i = 0; i < out.size(); i++) {
    FramebufferUtils::BindTexture(multisample, out[i]);
    switch (specs[i].TextureFormat) {
    case FramebufferTextureFormat::RGBA8:
      FramebufferUtils::AttachColorTexture(out[i], (int)samples, GL_RGBA8, GL_RGBA, width, height, (int)i);
      break;
    case FramebufferTextureFormat::RED_INTEGER:
      FramebufferUtils::AttachColorTexture(out[i], (int)samples, GL_R32I, GL_RED_INTEGER, width, height, (int)i);
      break;
    default:
      CE_API_CHECK(false, "ONLY COLOR ATTACHEMTS REQUIRED!");
    }
  }
  if (out.size() > 1) {
    CE_ASSERT(out.size() <= 4);
    GLenum buffers[4] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1, GL_COLOR_ATTACHMENT2, GL_COLOR_ATTACHMENT3};
    glDrawBuffers((GLsizei)out.size(), buffers);
  }
}

// The most samples the GPU takes for these attachments (integer ones may allow fewer).
uint32_t SupportedSamples(uint32_t wanted, const std::vector<FramebufferTextureSpecification> &colors) {
  if (wanted <= 1)
    return 1;
  GLint most = 1;
  glGetIntegerv(GL_MAX_SAMPLES, &most);
  for (const auto &c : colors)
    if (c.TextureFormat == FramebufferTextureFormat::RED_INTEGER) {
      GLint integer = 1;
      glGetIntegerv(GL_MAX_INTEGER_SAMPLES, &integer);
      most = std::min(most, integer);
    }
  uint32_t samples = 1;
  while (samples * 2 <= wanted && (GLint)(samples * 2) <= most)
    samples *= 2;
  return samples;
}

} // namespace

void OpenGLFramebuffer::Invalidate() {
  CE_PROFILE_FUNCTION();
  if (s_Bound == this)
    s_Bound = nullptr; // (OpenGL's resize leaves no framebuffer bound)
  Release();
  m_Specification.Samples = SupportedSamples(m_Specification.Samples, m_ColorAttachmentSpecifications);
  const bool multisample = IsMultisampled();
  const uint32_t w = m_Specification.Width, h = m_Specification.Height;

  // What's drawn into: multisampled attachments when there are samples, else the plain ones.
  glCreateFramebuffers(1, &m_RendererID);
  glBindFramebuffer(GL_FRAMEBUFFER, m_RendererID);
  MakeColorAttachments(m_ColorAttachmentSpecifications, m_Specification.Samples, w, h,
                       multisample ? m_MultisampleColors : m_ColorAttachments);

  if (m_DepthAttachmentSpecification.TextureFormat != FramebufferTextureFormat::None) {
    FramebufferUtils::CreateTextures(multisample, &m_DepthAttachment, 1);
    FramebufferUtils::BindTexture(multisample, m_DepthAttachment);
    switch (m_DepthAttachmentSpecification.TextureFormat) {
    case FramebufferTextureFormat::DEPTH24STENCIL8:
      FramebufferUtils::AttachDepthTexture(m_DepthAttachment, (int)m_Specification.Samples, GL_DEPTH24_STENCIL8,
                                           GL_DEPTH_STENCIL_ATTACHMENT, w, h);
      break;
    default:
      CE_API_CHECK(false, "ONLY DEPTH STENCILS REQUIRED!");
      break;
    }
  }
  if (m_ColorAttachmentSpecifications.empty())
    glDrawBuffer(GL_NONE); // Only depth-pass
  CE_API_CHECK(glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE, "Framebuffer is incomplete!");

  // ...and resolved into these.
  if (multisample) {
    glCreateFramebuffers(1, &m_ResolveID);
    glBindFramebuffer(GL_FRAMEBUFFER, m_ResolveID);
    MakeColorAttachments(m_ColorAttachmentSpecifications, 1, w, h, m_ColorAttachments);
    CE_API_CHECK(glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE, "Resolve framebuffer is incomplete!");
  }

  glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

void OpenGLFramebuffer::Resolve() const {
  if (!IsMultisampled() || !(m_NeedsResolve || s_Bound == this))
    return;
  GLint read = 0, draw = 0;
  glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &read);
  glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &draw);
  const GLint w = (GLint)m_Specification.Width, h = (GLint)m_Specification.Height;
  for (size_t i = 0; i < m_ColorAttachments.size(); ++i) {
    // (an integer attachment, the entity ids, takes one sample: they can't be averaged)
    glNamedFramebufferReadBuffer(m_RendererID, GL_COLOR_ATTACHMENT0 + (GLenum)i);
    glNamedFramebufferDrawBuffer(m_ResolveID, GL_COLOR_ATTACHMENT0 + (GLenum)i);
    glBlitNamedFramebuffer(m_RendererID, m_ResolveID, 0, 0, w, h, 0, 0, w, h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
  }
  glNamedFramebufferReadBuffer(m_RendererID, GL_COLOR_ATTACHMENT0);
  glBindFramebuffer(GL_READ_FRAMEBUFFER, (GLuint)read);
  glBindFramebuffer(GL_DRAW_FRAMEBUFFER, (GLuint)draw);
  m_NeedsResolve = false;
}

void OpenGLFramebuffer::Bind() {
  CE_PROFILE_FUNCTION();
  // The one drawn into before is done for now: resolved, ready to be shown.
  if (s_Bound && s_Bound != this)
    static_cast<OpenGLFramebuffer *>(s_Bound)->Resolve();
  glBindFramebuffer(GL_FRAMEBUFFER, m_RendererID);
  glViewport(0, 0, m_Specification.Width, m_Specification.Height);
  s_Bound = this;
  m_NeedsResolve = IsMultisampled();
  RenderCommand::NoteViewport(0, 0, m_Specification.Width, m_Specification.Height);
}

void OpenGLFramebuffer::Unbind() {
  CE_PROFILE_FUNCTION();
  Resolve();
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  if (s_Bound == this)
    s_Bound = nullptr;
}

void OpenGLFramebuffer::BindColorAttachmentTexture(uint32_t index, uint32_t slot) {
  CE_PROFILE_FUNCTION();
  Resolve();
  if (index < m_ColorAttachments.size())
    glBindTextureUnit(slot, m_ColorAttachments[index]);
}

void OpenGLFramebuffer::SetSamples(uint32_t samples) {
  CE_PROFILE_FUNCTION();
  samples = std::max(1u, samples);
  if (samples == m_Specification.Samples)
    return;
  m_Specification.Samples = samples;
  Invalidate();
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

  int pixelData = 0;
  Resolve();
  // (multisampled: from the resolved copy)
  const GLuint source = IsMultisampled() ? m_ResolveID : m_RendererID;
  GLint read = 0;
  glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &read);
  glBindFramebuffer(GL_READ_FRAMEBUFFER, source);
  glReadBuffer(GL_COLOR_ATTACHMENT0 + attachmentIndex);
  glReadPixels(x, y, 1, 1, GL_RED_INTEGER, GL_INT, &pixelData);
  glBindFramebuffer(GL_READ_FRAMEBUFFER, (GLuint)read);
  return pixelData;
}

void OpenGLFramebuffer::ReadColorPixels(uint32_t attachmentIndex, std::vector<uint8_t> &rgba) {
  CE_PROFILE_FUNCTION();
  CE_API_CHECK(attachmentIndex < m_ColorAttachments.size(), "No colour attachment {}", attachmentIndex);
  if (attachmentIndex >= m_ColorAttachments.size())
    return;
  rgba.resize((size_t)m_Specification.Width * m_Specification.Height * 4);
  Resolve();
  const GLuint source = IsMultisampled() ? m_ResolveID : m_RendererID;
  GLint read = 0;
  glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &read);
  glBindFramebuffer(GL_READ_FRAMEBUFFER, source);
  glReadBuffer(GL_COLOR_ATTACHMENT0 + attachmentIndex);
  glPixelStorei(GL_PACK_ALIGNMENT, 1);
  glReadPixels(0, 0, m_Specification.Width, m_Specification.Height, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
  glBindFramebuffer(GL_READ_FRAMEBUFFER, (GLuint)read);
}

void OpenGLFramebuffer::ClearAttachment(uint32_t attachmentIndex, int value) {
  CE_PROFILE_FUNCTION();
  CE_ASSERT(attachmentIndex < m_ColorAttachments.size());

  auto &spec = m_ColorAttachmentSpecifications[attachmentIndex];
  const GLenum format = FramebufferUtils::CatEngineFBTextureFormatToGL(spec.TextureFormat);
  glClearTexImage(m_ColorAttachments[attachmentIndex], 0, format, GL_INT, &value);
  // (the multisampled one is what's drawn into, and resolved over the other)
  if (IsMultisampled())
    glClearNamedFramebufferiv(m_RendererID, GL_COLOR, (GLint)attachmentIndex, &value);
}

} // namespace CatEngine
