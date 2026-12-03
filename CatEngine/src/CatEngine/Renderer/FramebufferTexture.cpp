#include "cepch.h" // IWYU pragma: keep
#include "FramebufferTexture.h"

namespace CatEngine {

namespace {
// What a framebuffer's texture samples as while that framebuffer is being drawn into.
const Ref<Texture2D> &White() {
  static Ref<Texture2D> s_White;
  if (!s_White) {
    TextureSpecification spec;
    spec.Width = spec.Height = 1;
    spec.Format = ImageFormat::RGBA8;
    spec.MinFilter = spec.MagFilter = TextureParameter::Nearest;
    spec.WrapOption = TextureWrapParameter::ClampToEdge;
    spec.GenerateMips = false;
    uint32_t white = 0xFFFFFFFFu;
    Buffer pixel;
    pixel.Data = &white;
    pixel.Size = sizeof(white);
    s_White = Texture2D::Create(spec, pixel);
  }
  return s_White;
}
} // namespace

FramebufferTexture2D::FramebufferTexture2D(Ref<Framebuffer> framebuffer, uint32_t attachment)
    : m_Framebuffer(std::move(framebuffer)), m_Attachment(attachment) {
  m_Specification.Format = ImageFormat::RGBA8;
  m_Specification.MinFilter = m_Specification.MagFilter = TextureParameter::Linear;
  m_Specification.WrapOption = TextureWrapParameter::ClampToEdge;
  m_Specification.GenerateMips = false;
}

const TextureSpecification &FramebufferTexture2D::GetSpecification() const {
  m_Specification.Width = GetWidth();
  m_Specification.Height = GetHeight();
  return m_Specification;
}

void FramebufferTexture2D::Bind(uint32_t slot) const {
  if (Framebuffer::GetBound() == m_Framebuffer.get()) {
    White()->Bind(slot);
    return;
  }
  m_Framebuffer->BindColorAttachmentTexture(m_Attachment, slot);
}

} // namespace CatEngine
