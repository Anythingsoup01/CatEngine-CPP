#pragma once

#include "CatEngine/Renderer/Buffer.h"
#include "CatEngine/Renderer/UniformBuffer.h"
#include "CatEngine/Renderer/VertexArray.h"
#include "VulkanCommon.h"

namespace CatEngine {

// A buffer the GPU reads: filled once (in device memory), or rewritten per draw batch (then each
// SetData goes into the frame's ring memory, so earlier draws in the frame keep their data).
class VulkanVertexBuffer : public VertexBuffer {
public:
  explicit VulkanVertexBuffer(uint32_t size);
  VulkanVertexBuffer(float *vertices, uint32_t size);
  ~VulkanVertexBuffer();

  void Bind() const override {}
  void Unbind() const override {}
  const BufferLayout &GetLayout() const override { return m_Layout; }
  void SetLayout(const BufferLayout &layout) override { m_Layout = layout; }
  void SetData(const void *data, uint32_t size) override;

  // Where the vertices are now (copied into this frame's memory if they were set in an earlier one).
  VkBuffer GetBuffer();
  VkDeviceSize GetOffset() const { return m_CurrentOffset; }

private:
  void Upload();

  BufferLayout m_Layout;
  std::vector<uint8_t> m_Shadow; // a rewritten buffer's data
  uint64_t m_Serial = 0;
  VkBuffer m_Buffer = VK_NULL_HANDLE;
  VmaAllocation m_Allocation = VK_NULL_HANDLE;
  VkBuffer m_Current = VK_NULL_HANDLE;
  VkDeviceSize m_CurrentOffset = 0;
};

class VulkanIndexBuffer : public IndexBuffer {
public:
  VulkanIndexBuffer(uint32_t *indices, uint32_t count);
  ~VulkanIndexBuffer();
  void Bind() const override {}
  void Unbind() const override {}
  uint32_t GetCount() const override { return m_Count; }
  VkBuffer GetBuffer() const { return m_Buffer; }

private:
  VkBuffer m_Buffer = VK_NULL_HANDLE;
  VmaAllocation m_Allocation = VK_NULL_HANDLE;
  uint32_t m_Count = 0;
};

class VulkanVertexArray : public VertexArray {
public:
  void Bind() const override;
  void Unbind() const override {}
  void AddVertexBuffer(const Ref<VertexBuffer> &vertexBuffer) override;
  void SetIndexBuffer(const Ref<IndexBuffer> &indexBuffer) override { m_IndexBuffer = indexBuffer; }
  const std::vector<Ref<VertexBuffer>> &GetVertexBuffers() const override { return m_VertexBuffers; }
  const Ref<IndexBuffer> &GetIndexBuffer() const override { return m_IndexBuffer; }

  const std::vector<VkVertexInputBindingDescription> &GetBindings() const { return m_Bindings; }
  const std::vector<VkVertexInputAttributeDescription> &GetAttributes() const { return m_Attributes; }
  uint64_t GetLayoutHash() const { return m_LayoutHash; }

private:
  std::vector<Ref<VertexBuffer>> m_VertexBuffers;
  Ref<IndexBuffer> m_IndexBuffer;
  std::vector<VkVertexInputBindingDescription> m_Bindings;
  std::vector<VkVertexInputAttributeDescription> m_Attributes;
  uint64_t m_LayoutHash = 1469598103934665603ull;
  uint32_t m_Location = 0;
};

// A uniform block: each SetData is a new copy in the frame's ring memory (draws before it keep
// the old values, as with OpenGL's ordered updates).
class VulkanUniformBuffer : public UniformBuffer {
public:
  VulkanUniformBuffer(uint32_t size, uint32_t binding);
  void SetData(const void *data, uint32_t size, uint32_t offset = 0) override;

private:
  std::vector<uint8_t> m_Data;
  uint32_t m_Binding;
};

} // namespace CatEngine
