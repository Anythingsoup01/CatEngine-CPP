#include "cepch.h" // IWYU pragma: keep

#include "VulkanBuffer.h"

#include "VulkanContext.h"

#include <cstring>

namespace CatEngine {

namespace {

// A device-local buffer filled once, through this frame's ring memory.
void CreateStaticBuffer(const void *data, VkDeviceSize size, VkBufferUsageFlags usage, VkBuffer &buffer,
                        VmaAllocation &allocation) {
  VulkanContext &ctx = VulkanContext::Get();
  VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
  info.size = std::max<VkDeviceSize>(size, 4);
  info.usage = usage | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
  VmaAllocationCreateInfo alloc{};
  alloc.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
  CE_VK_CHECK(vmaCreateBuffer(ctx.GetAllocator(), &info, &alloc, &buffer, &allocation, nullptr));
  ctx.Track((uint64_t)buffer, [allocator = ctx.GetAllocator(), buffer, allocation] {
    vmaDestroyBuffer(allocator, buffer, allocation);
  });
  if (!data || size == 0)
    return;
  VulkanContext::Transient staging = ctx.AllocateTransient(size);
  std::memcpy(staging.Mapped, data, size);
  ctx.RecordOutsideRendering([&](VkCommandBuffer cmd) {
    VkBufferCopy copy{staging.Offset, 0, size};
    vkCmdCopyBuffer(cmd, staging.Buffer, buffer, 1, &copy);
    VkMemoryBarrier2 barrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER_2};
    barrier.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
    barrier.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    barrier.dstStageMask = VK_PIPELINE_STAGE_2_VERTEX_INPUT_BIT | VK_PIPELINE_STAGE_2_INDEX_INPUT_BIT;
    barrier.dstAccessMask = VK_ACCESS_2_VERTEX_ATTRIBUTE_READ_BIT | VK_ACCESS_2_INDEX_READ_BIT;
    VkDependencyInfo dependency{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    dependency.memoryBarrierCount = 1;
    dependency.pMemoryBarriers = &barrier;
    vkCmdPipelineBarrier2(cmd, &dependency);
  });
}

void DestroyBufferDeferred(VkBuffer buffer, VmaAllocation allocation) {
  if (!buffer || !VulkanContext::IsAlive())
    return;
  VulkanContext &ctx = VulkanContext::Get();
  ctx.Untrack((uint64_t)buffer);
  ctx.Defer([allocator = ctx.GetAllocator(), buffer, allocation] { vmaDestroyBuffer(allocator, buffer, allocation); });
}

VkFormat AttributeFormat(ShaderDataType type) {
  switch (type) {
  case ShaderDataType::Vec: return VK_FORMAT_R32_SFLOAT;
  case ShaderDataType::Vec2: return VK_FORMAT_R32G32_SFLOAT;
  case ShaderDataType::Vec3: return VK_FORMAT_R32G32B32_SFLOAT;
  case ShaderDataType::Vec4: return VK_FORMAT_R32G32B32A32_SFLOAT;
  case ShaderDataType::Mat3: return VK_FORMAT_R32G32B32_SFLOAT;    // per column
  case ShaderDataType::Mat4: return VK_FORMAT_R32G32B32A32_SFLOAT; // per column
  case ShaderDataType::U32: return VK_FORMAT_R32_UINT;
  case ShaderDataType::Int: return VK_FORMAT_R32_SINT;
  case ShaderDataType::Int2: return VK_FORMAT_R32G32_SINT;
  case ShaderDataType::Int3: return VK_FORMAT_R32G32B32_SINT;
  case ShaderDataType::Int4: return VK_FORMAT_R32G32B32A32_SINT;
  case ShaderDataType::Bool: return VK_FORMAT_R8_UINT;
  default: return VK_FORMAT_UNDEFINED;
  }
}

} // namespace

// ---- Vertex buffers ----

VulkanVertexBuffer::VulkanVertexBuffer(uint32_t size) {
  CE_PROFILE_FUNCTION();
  m_Shadow.reserve(size);
}

VulkanVertexBuffer::VulkanVertexBuffer(float *vertices, uint32_t size) {
  CE_PROFILE_FUNCTION();
  CreateStaticBuffer(vertices, size, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, m_Buffer, m_Allocation);
  m_Current = m_Buffer;
}

VulkanVertexBuffer::~VulkanVertexBuffer() {
  CE_PROFILE_FUNCTION();
  DestroyBufferDeferred(m_Buffer, m_Allocation);
}

void VulkanVertexBuffer::SetData(const void *data, uint32_t size) {
  CE_PROFILE_FUNCTION();
  if (m_Buffer) { // a static buffer, rewritten: a new one (the old one may be in use this frame)
    DestroyBufferDeferred(m_Buffer, m_Allocation);
    CreateStaticBuffer(data, size, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, m_Buffer, m_Allocation);
    m_Current = m_Buffer;
    return;
  }
  m_Shadow.assign((const uint8_t *)data, (const uint8_t *)data + size);
  Upload();
}

void VulkanVertexBuffer::Upload() {
  CE_PROFILE_FUNCTION();
  VulkanContext &ctx = VulkanContext::Get();
  m_Serial = ctx.GetFrameSerial();
  if (m_Shadow.empty()) {
    m_Current = VK_NULL_HANDLE;
    return;
  }
  VulkanContext::Transient t = ctx.AllocateTransient(m_Shadow.size());
  std::memcpy(t.Mapped, m_Shadow.data(), m_Shadow.size());
  m_Current = t.Buffer;
  m_CurrentOffset = t.Offset;
}

VkBuffer VulkanVertexBuffer::GetBuffer() {
  if (!m_Buffer && m_Serial != VulkanContext::Get().GetFrameSerial())
    Upload(); // last set in an earlier frame: its ring memory has been reused
  return m_Current;
}

// ---- Index buffers ----

VulkanIndexBuffer::VulkanIndexBuffer(uint32_t *indices, uint32_t count) : m_Count(count) {
  CE_PROFILE_FUNCTION();
  CreateStaticBuffer(indices, (VkDeviceSize)count * sizeof(uint32_t), VK_BUFFER_USAGE_INDEX_BUFFER_BIT, m_Buffer,
                     m_Allocation);
}

VulkanIndexBuffer::~VulkanIndexBuffer() {
  CE_PROFILE_FUNCTION();
  DestroyBufferDeferred(m_Buffer, m_Allocation);
}

// ---- Vertex arrays ----

void VulkanVertexArray::Bind() const {
  CE_PROFILE_FUNCTION();
  VulkanContext::Get().BindVertexArray(const_cast<VulkanVertexArray *>(this));
}

void VulkanVertexArray::AddVertexBuffer(const Ref<VertexBuffer> &vertexBuffer) {
  CE_PROFILE_FUNCTION();
  const BufferLayout &layout = vertexBuffer->GetLayout();
  CE_API_CHECK(!layout.GetElements().empty(), "Vertex buffer has no layout!");
  const uint32_t binding = (uint32_t)m_VertexBuffers.size();
  m_Bindings.push_back({binding, layout.GetStride(), VK_VERTEX_INPUT_RATE_VERTEX});
  auto mix = [&](uint64_t v) { m_LayoutHash = (m_LayoutHash ^ v) * 1099511628211ull; };
  mix(binding);
  mix(layout.GetStride());
  for (const BufferElements &element : layout) {
    const VkFormat format = AttributeFormat(element.Type);
    const bool matrix = element.Type == ShaderDataType::Mat3 || element.Type == ShaderDataType::Mat4;
    const uint32_t columns = element.Type == ShaderDataType::Mat3 ? 3 : element.Type == ShaderDataType::Mat4 ? 4 : 1;
    const uint32_t columnSize = matrix ? element.Size / columns : element.Size;
    for (uint32_t c = 0; c < columns; ++c) {
      m_Attributes.push_back({m_Location, binding, format, element.Offset + c * columnSize});
      mix(m_Location);
      mix(format);
      mix(element.Offset + c * columnSize);
      ++m_Location;
    }
  }
  m_VertexBuffers.push_back(vertexBuffer);
}

// ---- Uniform buffers ----

VulkanUniformBuffer::VulkanUniformBuffer(uint32_t size, uint32_t binding) : m_Data(size, 0), m_Binding(binding) {
  CE_PROFILE_FUNCTION();
}

void VulkanUniformBuffer::SetData(const void *data, uint32_t size, uint32_t offset) {
  CE_PROFILE_FUNCTION();
  if (offset + size > m_Data.size())
    m_Data.resize(offset + size);
  std::memcpy(m_Data.data() + offset, data, size);
  VulkanContext::Get().SetUniform(m_Binding, m_Data.data(), (uint32_t)m_Data.size());
}

} // namespace CatEngine
