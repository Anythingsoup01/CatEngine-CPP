#pragma once

#include "CatEngine/Renderer/Framebuffer.h"

namespace CatEngine {

	class OpenGLFramebuffer : public Framebuffer
	{
	public:
		OpenGLFramebuffer(const FramebufferSpecification& spec);
		virtual ~OpenGLFramebuffer();

		void Invalidate();

		virtual void Bind() override;
		virtual void Unbind() override;

		virtual void Resize(uint32_t width, uint32_t height) override;
		virtual void SetSamples(uint32_t samples) override;
		virtual int ReadPixel(uint32_t attachmentIndex, int x, int y) override;
		virtual void ReadColorPixels(uint32_t attachmentIndex, std::vector<uint8_t> &rgba) override;

		virtual void ClearAttachment(uint32_t attachmentIndex, int value) override;

		// (multisampled: resolved first)
		virtual uint32_t GetColorAttachmentRendererID(uint32_t index = 0) const override { CE_API_ASSERT(index < m_ColorAttachments.size(), ""); Resolve(); return m_ColorAttachments[index]; }

		virtual uint64_t GetColorAttachmentImGuiID(uint32_t index = 0) const override { return GetColorAttachmentRendererID(index); }
		virtual const FramebufferSpecification& GetSpecification() const override { return m_Specification; }
		virtual void BindColorAttachmentTexture(uint32_t index, uint32_t slot) override;
	private:
		uint32_t m_RendererID = 0;
		FramebufferSpecification m_Specification;

		std::vector<FramebufferTextureSpecification> m_ColorAttachmentSpecifications;
		FramebufferTextureSpecification m_DepthAttachmentSpecification = FramebufferTextureFormat::None;

		std::vector<uint32_t> m_ColorAttachments;
		uint32_t m_DepthAttachment = 0;

		// Multisampled: drawing goes to these (in m_RendererID); m_ColorAttachments (in
		// m_ResolveID) are them resolved, when something reads them after drawing.
		void Resolve() const;
		void Release();
		bool IsMultisampled() const { return m_Specification.Samples > 1; }
		uint32_t m_ResolveID = 0;
		std::vector<uint32_t> m_MultisampleColors;
		mutable bool m_NeedsResolve = false;
	};

}
