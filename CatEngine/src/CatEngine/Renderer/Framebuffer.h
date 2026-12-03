#pragma once

namespace CatEngine {

enum class FramebufferTextureFormat {
  None = 0,

  // Color
  RGBA8,
  RED_INTEGER,

  // Depth/stencil
  DEPTH24STENCIL8,

  // Defaults
  Depth = DEPTH24STENCIL8
};

struct FramebufferTextureSpecification {
  FramebufferTextureSpecification() = default;
  FramebufferTextureSpecification(FramebufferTextureFormat format)
      : TextureFormat(format) {}

  FramebufferTextureFormat TextureFormat = FramebufferTextureFormat::None;
  // TODO: filtering/wrap
};

struct FramebufferAttachmentSpecification {
  FramebufferAttachmentSpecification() = default;
  FramebufferAttachmentSpecification(
      std::initializer_list<FramebufferTextureSpecification> attachments)
      : Attachments(attachments) {}

  std::vector<FramebufferTextureSpecification> Attachments;
};

struct FramebufferSpecification {
  uint32_t Width = 0, Height = 0;
  FramebufferAttachmentSpecification Attachments;
  // Multisampling (anti-aliasing): 1, 2, 4 or 8 samples a pixel (up to what the GPU allows).
  // Drawing goes to multisampled attachments; what's read, sampled or shown is them resolved.
  uint32_t Samples = 1;

  bool SwapChainTarget = false;
};

class Framebuffer {
public:
  virtual ~Framebuffer() = default;

  virtual void Bind() = 0;
  virtual void Unbind() = 0;

  virtual void Resize(uint32_t width, uint32_t height) = 0;
  // Another sample count (the attachments are made again, blank).
  virtual void SetSamples(uint32_t samples) = 0;
  virtual int ReadPixel(uint32_t attachmentIndex, int x, int y) = 0;
  // The pixel as of a frame or two ago, without waiting for the GPU (ReadPixel waits for all of
  // its work to finish: every frame, that's a stall). Each call asks for (x, y) again; the answer
  // is the last one the GPU has finished, -1 until there is one. (Where reading costs no stall,
  // the same as ReadPixel.)
  virtual int ReadPixelLatest(uint32_t attachmentIndex, int x, int y) { return ReadPixel(attachmentIndex, x, y); }
  // The whole RGBA8 colour attachment, bottom row first (as stored). The framebuffer must be bound.
  virtual void ReadColorPixels(uint32_t attachmentIndex, std::vector<uint8_t> &rgba) = 0;

  virtual void ClearAttachment(uint32_t attachmentIndex, int value) = 0;

  virtual uint32_t GetColorAttachmentRendererID(uint32_t index = 0) const = 0;
  // What ImGui::Image takes for a colour attachment (OpenGL: the GL id; Vulkan: a descriptor set).
  virtual uint64_t GetColorAttachmentImGuiID(uint32_t index = 0) const = 0;

  virtual const FramebufferSpecification &GetSpecification() const = 0;

  // A colour attachment as a texture in `slot` (what it last rendered; a shadow map, say).
  virtual void BindColorAttachmentTexture(uint32_t index, uint32_t slot) = 0;

  // The framebuffer drawing goes to now (null: the window).
  static Framebuffer *GetBound() { return s_Bound; }

  static Ref<Framebuffer> Create(const FramebufferSpecification &spec);

protected:
  static inline Framebuffer *s_Bound = nullptr; // (set by the platforms' Bind / Unbind)
};

} // namespace CatEngine
