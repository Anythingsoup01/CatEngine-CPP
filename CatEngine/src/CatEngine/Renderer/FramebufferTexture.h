#pragma once

#include "CatEngine/Renderer/Framebuffer.h"
#include "CatEngine/Renderer/Texture.h"

namespace CatEngine {

// ---------------------------------------------------------------------------------------------
// A framebuffer's colour image as a texture, for anything that takes one: a material, a sprite, a
// UI panel. What's drawn into the framebuffer shows wherever it's used (a mirror, a security
// camera's screen). Its pixels come only from rendering: SetData and new specifications change
// nothing. While the framebuffer itself is being drawn into (a mirror that sees itself), it
// samples as white, so nothing reads the image being written.
// ---------------------------------------------------------------------------------------------
class FramebufferTexture2D final : public Texture2D {
public:
  FramebufferTexture2D(Ref<Framebuffer> framebuffer, uint32_t attachment = 0);

  const TextureSpecification &GetSpecification() const override;
  uint32_t GetWidth() const override { return m_Framebuffer->GetSpecification().Width; }
  uint32_t GetHeight() const override { return m_Framebuffer->GetSpecification().Height; }
  uint32_t GetRendererID() const override { return m_Framebuffer->GetColorAttachmentRendererID(m_Attachment); }
  uint64_t GetImGuiTextureID() const override { return m_Framebuffer->GetColorAttachmentImGuiID(m_Attachment); }
  void SetData(Buffer) override {}
  void Bind(uint32_t slot) const override;
  bool IsLoaded() const override { return true; }
  bool operator==(const Texture &other) const override { return this == &other; }
  void RecreateTextureWithNewSpecification(const TextureSpecification &, Buffer) override {}

  const Ref<Framebuffer> &GetFramebuffer() const { return m_Framebuffer; }

private:
  Ref<Framebuffer> m_Framebuffer;
  uint32_t m_Attachment;
  mutable TextureSpecification m_Specification; // (kept up to date with the framebuffer's size)
};

} // namespace CatEngine
