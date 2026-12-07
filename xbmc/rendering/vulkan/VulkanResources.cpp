/*
 *  Copyright (C) 2005-2018 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#include "VulkanResources.h"

#include "VertexBuffer.h"
#include "VulkanDevice.h"

#include <algorithm>
#include <bit>
#include <map>

using namespace KODI::RENDERING::VULKAN;

CVulkanResources::CVulkanResources(CVulkanDevice& device) : m_device(device)
{
}

void CVulkanResources::CopyBuffer(vk::Buffer& srcBuffer, vk::Buffer& dstBuffer, vk::DeviceSize size)
{
  auto commandBuffer = BeginSingleTimeCommands();

  vk::BufferCopy bufferCopy(0, 0, size);
  commandBuffer->copyBuffer(srcBuffer, dstBuffer, bufferCopy);
  EndSingleTimeCommands(std::move(commandBuffer));
}

std::tuple<CVulkanUnique<vk::raii::Buffer>, CVulkanUnique<vk::raii::DeviceMemory>>
CVulkanResources::CreateUniqueVertexBuffer(size_t size)
{
  vk::DeviceSize bufferSize = sizeof(Vertex) * size;

  auto [buffer, deviceMemory] = CreateBuffer(bufferSize, vk::BufferUsageFlagBits::eVertexBuffer,
                                             vk::MemoryPropertyFlagBits::eHostVisible |
                                                 vk::MemoryPropertyFlagBits::eHostCoherent);

  return {std::move(buffer), std::move(deviceMemory)};
}

void CVulkanResources::UpdateVertexBuffer(vk::raii::DeviceMemory& bufferMemory,
                                          const std::vector<Vertex>& vertices)
{
  vk::DeviceSize bufferSize = sizeof(Vertex) * vertices.size();

  auto data = bufferMemory.mapMemory(0, bufferSize);
  std::ranges::copy(vertices, static_cast<Vertex*>(data));
  bufferMemory.unmapMemory();
}

std::tuple<CVulkanUnique<vk::raii::Buffer>, CVulkanUnique<vk::raii::DeviceMemory>>
CVulkanResources::CreateUniqueIndexBuffer(size_t count)
{
  vk::DeviceSize bufferSize = sizeof(uint16_t) * count;

  auto [buffer, deviceMemory] = CreateBuffer(bufferSize, vk::BufferUsageFlagBits::eIndexBuffer,
                                             vk::MemoryPropertyFlagBits::eHostVisible |
                                                 vk::MemoryPropertyFlagBits::eHostCoherent);

  return {std::move(buffer), std::move(deviceMemory)};
}

void CVulkanResources::UpdateIndexBuffer(vk::raii::DeviceMemory& bufferMemory,
                                         const std::vector<uint16_t>& indices)
{
  vk::DeviceSize bufferSize = sizeof(indices[0]) * indices.size();

  auto data = bufferMemory.mapMemory(0, bufferSize);
  std::ranges::copy(indices, static_cast<uint16_t*>(data));
  bufferMemory.unmapMemory();
}

uint32_t CVulkanResources::FindMemoryType(uint32_t typeFilter, vk::MemoryPropertyFlags properties)
{
  auto physicalDeviceMemoryProperties = m_device.GetPhysicalDevice().getMemoryProperties();

  for (uint32_t i = 0; i < physicalDeviceMemoryProperties.memoryTypeCount; i++)
  {
    if ((typeFilter & (1 << i)) &&
        (physicalDeviceMemoryProperties.memoryTypes[i].propertyFlags & properties) == properties)
      return i;
  }

  throw std::runtime_error("failed to find memory type");
}

std::tuple<CVulkanUnique<vk::raii::Buffer>, CVulkanUnique<vk::raii::DeviceMemory>>
CVulkanResources::CreateBuffer(vk::DeviceSize size,
                               vk::BufferUsageFlags usage,
                               vk::MemoryPropertyFlags properties)
{
  vk::BufferCreateInfo bufferCreateInfo;
  bufferCreateInfo.setSize(size).setUsage(usage).setSharingMode(vk::SharingMode::eExclusive);

  auto buffer =
      m_device.MakeUnique<vk::raii::Buffer>(m_device.GetDevice().createBuffer(bufferCreateInfo));

  auto memoryRequirements = buffer->getMemoryRequirements();

  vk::MemoryAllocateInfo memoryAllocateInfo;
  memoryAllocateInfo.setAllocationSize(memoryRequirements.size)
      .setMemoryTypeIndex(FindMemoryType(memoryRequirements.memoryTypeBits, properties));

  auto bufferMemory = m_device.MakeUnique<vk::raii::DeviceMemory>(
      m_device.GetDevice().allocateMemory(memoryAllocateInfo));

  buffer->bindMemory(**bufferMemory, 0);

  return {std::move(buffer), std::move(bufferMemory)};
}

std::tuple<CVulkanUnique<vk::raii::Image>, CVulkanUnique<vk::raii::DeviceMemory>> CVulkanResources::
    CreateImage(vk::Extent2D extent,
                vk::Format format,
                vk::ImageTiling tiling,
                vk::ImageUsageFlags usage,
                vk::MemoryPropertyFlags properties)
{
  vk::ImageCreateInfo imageCreateInfo;
  imageCreateInfo.setImageType(vk::ImageType::e2D)
      .setFormat(format)
      .setExtent(vk::Extent3D(extent, 1))
      .setMipLevels(1)
      .setArrayLayers(1)
      .setSamples(vk::SampleCountFlagBits::e1)
      .setTiling(tiling)
      .setUsage(usage)
      .setSharingMode(vk::SharingMode::eExclusive)
      .setInitialLayout(vk::ImageLayout::eUndefined);

  auto image = m_device.MakeUnique<vk::raii::Image>(m_device.GetDevice(), imageCreateInfo);

  auto memoryRequirements = image->getMemoryRequirements();

  vk::MemoryAllocateInfo memoryAllocateInfo;
  memoryAllocateInfo.setAllocationSize(memoryRequirements.size)
      .setMemoryTypeIndex(FindMemoryType(memoryRequirements.memoryTypeBits, properties));

  auto imageMemory =
      m_device.MakeUnique<vk::raii::DeviceMemory>(m_device.GetDevice(), memoryAllocateInfo);

  image->bindMemory(*(*imageMemory), 0);

  return {std::move(image), std::move(imageMemory)};
}

std::unique_ptr<vk::raii::CommandBuffer> CVulkanResources::BeginSingleTimeCommands()
{
  vk::CommandBufferAllocateInfo commandBufferAllocateInfo;
  commandBufferAllocateInfo.setCommandPool(*m_device.GetCommandPool())
      .setLevel(vk::CommandBufferLevel::ePrimary)
      .setCommandBufferCount(1);

  auto commandBuffers = m_device.GetDevice().allocateCommandBuffers(commandBufferAllocateInfo);

  vk::CommandBufferBeginInfo commandBufferBeginInfo(vk::CommandBufferUsageFlagBits::eOneTimeSubmit);

  commandBuffers[0].begin(commandBufferBeginInfo);

  return std::make_unique<vk::raii::CommandBuffer>(std::move(commandBuffers[0]));
}

bool CVulkanResources::EndSingleTimeCommands(std::unique_ptr<vk::raii::CommandBuffer> commandBuffer,
                                             vk::Fence fence)
{
  commandBuffer->end();

  vk::SubmitInfo submitInfo;
  submitInfo.setCommandBuffers(**commandBuffer);

  if (m_device.IsDeviceLost())
    return false;

  try
  {
    m_device.GetGraphicsQueue().submit(submitInfo, fence);
  }
  catch (const vk::DeviceLostError& err)
  {
    m_device.OnDeviceLost(err);
    return false;
  }

  // later submissions to the queue run after it, so it only has to outlive its execution
  m_device.Retire(std::move(commandBuffer));
  return true;
}

CVulkanResources::StagingBuffer* CVulkanResources::AcquireStagingBuffer(vk::DeviceSize size)
{
  auto& device = m_device.GetDevice();

  std::lock_guard lock(m_stagingMutex);

  // a buffer is free once the GPU is done with the upload that used it
  StagingBuffer* staging{nullptr};
  for (auto& candidate : m_staging)
  {
    if (candidate->inUse)
      continue;

    if (candidate->pending)
    {
      if (candidate->fence->getStatus() != vk::Result::eSuccess)
        continue;

      device.resetFences(**candidate->fence);
      candidate->pending = false;
    }

    if (candidate->size >= size)
    {
      staging = candidate.get();
      break;
    }

    if (!staging)
      staging = candidate.get();
  }

  if (!staging)
  {
    m_staging.push_back(std::make_unique<StagingBuffer>());
    staging = m_staging.back().get();
    staging->fence = std::make_unique<vk::raii::Fence>(device, vk::FenceCreateInfo());
  }

  if (staging->size < size)
  {
    // grow in steps so that the uploads of a size are served by one buffer
    constexpr vk::DeviceSize MIN_SIZE{1024 * 1024};
    const vk::DeviceSize newSize = std::max(MIN_SIZE, std::bit_ceil(size));

    staging->buffer.reset();
    staging->memory.reset();
    std::tie(staging->buffer, staging->memory) = CreateBuffer(
        newSize, vk::BufferUsageFlagBits::eTransferSrc,
        vk::MemoryPropertyFlagBits::eHostVisible | vk::MemoryPropertyFlagBits::eHostCoherent);
    staging->mapped = staging->memory->mapMemory(0, VK_WHOLE_SIZE);
    staging->size = newSize;
  }

  staging->inUse = true;
  return staging;
}

void CVulkanResources::ReleaseStagingBuffer(StagingBuffer* staging, bool submitted)
{
  std::lock_guard lock(m_stagingMutex);
  staging->pending = submitted;
  staging->inUse = false;
}

void CVulkanResources::RecordImageLayoutTransition(const vk::raii::CommandBuffer& commandBuffer,
                                                   const vk::raii::Image& image,
                                                   vk::ImageLayout oldLayout,
                                                   vk::ImageLayout newLayout)
{
  vk::ImageSubresourceRange subResourceRange;
  subResourceRange.setAspectMask(vk::ImageAspectFlagBits::eColor)
      .setBaseMipLevel(0)
      .setLevelCount(1)
      .setBaseArrayLayer(0)
      .setLayerCount(1);

  vk::ImageMemoryBarrier imageMemoryBarrier;
  imageMemoryBarrier.setOldLayout(oldLayout)
      .setNewLayout(newLayout)
      .setSrcQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
      .setDstQueueFamilyIndex(VK_QUEUE_FAMILY_IGNORED)
      .setImage(*image)
      .setSubresourceRange(subResourceRange);

  vk::PipelineStageFlags sourceStage;
  vk::PipelineStageFlags destinationStage;

  if (oldLayout == vk::ImageLayout::eUndefined && newLayout == vk::ImageLayout::eTransferDstOptimal)
  {
    imageMemoryBarrier.setSrcAccessMask(vk::AccessFlags());
    imageMemoryBarrier.setDstAccessMask(vk::AccessFlagBits::eTransferWrite);

    // the image can still be sampled by the frames in flight
    sourceStage = vk::PipelineStageFlagBits::eFragmentShader;
    destinationStage = vk::PipelineStageFlagBits::eTransfer;
  }
  else if (oldLayout == vk::ImageLayout::eTransferDstOptimal &&
           newLayout == vk::ImageLayout::eShaderReadOnlyOptimal)
  {
    imageMemoryBarrier.setSrcAccessMask(vk::AccessFlagBits::eTransferWrite);
    imageMemoryBarrier.setDstAccessMask(vk::AccessFlagBits::eShaderRead);

    sourceStage = vk::PipelineStageFlagBits::eTransfer;
    destinationStage = vk::PipelineStageFlagBits::eFragmentShader;
  }
  else
    throw std::invalid_argument("unimplemented");

  commandBuffer.pipelineBarrier(sourceStage, destinationStage, {}, nullptr, nullptr,
                                imageMemoryBarrier);
}

void CVulkanResources::RecordCopyBufferToImage(const vk::raii::CommandBuffer& commandBuffer,
                                               const vk::raii::Buffer& buffer,
                                               const vk::Extent3D& bufferExtent,
                                               const vk::raii::Image& image,
                                               const vk::Extent3D& extent)
{
  vk::ImageSubresourceLayers subResourceLayers;
  subResourceLayers.setAspectMask(vk::ImageAspectFlagBits::eColor)
      .setMipLevel(0)
      .setBaseArrayLayer(0)
      .setLayerCount(1);

  vk::BufferImageCopy bufferImageCopy;
  bufferImageCopy.setImageSubresource(subResourceLayers)
      .setImageOffset(vk::Offset3D(0, 0, 0))
      .setImageExtent(extent)
      .setBufferRowLength(extent.width)
      .setBufferImageHeight(bufferExtent.height);

  commandBuffer.copyBufferToImage(*buffer, *image, vk::ImageLayout::eTransferDstOptimal,
                                  bufferImageCopy);
}

bool CVulkanResources::SupportsFormat(vk::Format format) const
{
  return static_cast<bool>(
      m_device.GetPhysicalDevice().getFormatProperties(format).optimalTilingFeatures &
      vk::FormatFeatureFlagBits::eSampledImage);
}

void CVulkanResources::UploadImage(const vk::raii::Image& image,
                                   const vk::Extent2D& extent,
                                   const void* pixels,
                                   vk::DeviceSize size)
{
  StagingBuffer* staging = AcquireStagingBuffer(size);
  std::copy_n(static_cast<const uint8_t*>(pixels), size, static_cast<uint8_t*>(staging->mapped));

  auto commandBuffer = BeginSingleTimeCommands();

  RecordImageLayoutTransition(*commandBuffer, image, vk::ImageLayout::eUndefined,
                              vk::ImageLayout::eTransferDstOptimal);

  vk::ImageSubresourceLayers subResourceLayers;
  subResourceLayers.setAspectMask(vk::ImageAspectFlagBits::eColor)
      .setMipLevel(0)
      .setBaseArrayLayer(0)
      .setLayerCount(1);

  // rows are tightly packed: zero row length and image height take the image extent
  vk::BufferImageCopy bufferImageCopy;
  bufferImageCopy.setImageSubresource(subResourceLayers)
      .setImageOffset(vk::Offset3D(0, 0, 0))
      .setImageExtent(vk::Extent3D(extent, 1));

  commandBuffer->copyBufferToImage(**staging->buffer, *image, vk::ImageLayout::eTransferDstOptimal,
                                   bufferImageCopy);

  RecordImageLayoutTransition(*commandBuffer, image, vk::ImageLayout::eTransferDstOptimal,
                              vk::ImageLayout::eShaderReadOnlyOptimal);

  const bool submitted = EndSingleTimeCommands(std::move(commandBuffer), **staging->fence);
  ReleaseStagingBuffer(staging, submitted);
}

std::map<vk::Format, uint8_t> vulkanFormatSize = {
    {vk::Format::eR8Snorm, 1},     {vk::Format::eR8Unorm, 1},       {vk::Format::eR8G8B8A8Unorm, 4},
    {vk::Format::eR8G8B8Snorm, 3}, {vk::Format::eR8G8B8A8Snorm, 4}, {vk::Format::eB8G8R8A8Unorm, 4},
};

void CVulkanResources::CopyRegion(const vk::raii::Image& image,
                                  const vk::Extent3D& imageExtent,
                                  const vk::Extent3D& extent,
                                  const vk::Offset3D& offset,
                                  const vk::Format& format,
                                  unsigned char* pixels,
                                  uint32_t pitch)
{
  vk::DeviceSize imageSize = imageExtent.width * imageExtent.height * vulkanFormatSize[format];

  StagingBuffer* staging = AcquireStagingBuffer(imageSize);
  void* data = staging->mapped;

  uint8_t* source = pixels;
  uint8_t* target = static_cast<uint8_t*>(data) +
                    offset.y * imageExtent.width * vulkanFormatSize[format] + offset.x;

  for (uint32_t y = offset.y; y < extent.height; y++)
  {
    std::copy_n(source, extent.width * vulkanFormatSize[format] - offset.x, target);
    source += pitch * vulkanFormatSize[format];
    target += imageExtent.width * vulkanFormatSize[format];
  }

  auto commandBuffer = BeginSingleTimeCommands();

  RecordImageLayoutTransition(*commandBuffer, image, vk::ImageLayout::eUndefined,
                              vk::ImageLayout::eTransferDstOptimal);
  RecordCopyBufferToImage(
      *commandBuffer, *staging->buffer,
      vk::Extent3D(imageExtent.width * vulkanFormatSize[format], imageExtent.height, 1), image,
      imageExtent);
  RecordImageLayoutTransition(*commandBuffer, image, vk::ImageLayout::eTransferDstOptimal,
                              vk::ImageLayout::eShaderReadOnlyOptimal);

  const bool submitted = EndSingleTimeCommands(std::move(commandBuffer), **staging->fence);
  ReleaseStagingBuffer(staging, submitted);
}

CVulkanUnique<vk::raii::ImageView> CVulkanResources::CreateImageView(
    const vk::raii::Image& image, vk::Format format, vk::ComponentMapping components)
{
  vk::ImageSubresourceRange subResourceRange;
  subResourceRange.setAspectMask(vk::ImageAspectFlagBits::eColor)
      .setBaseMipLevel(0)
      .setLevelCount(1)
      .setBaseArrayLayer(0)
      .setLayerCount(1);

  vk::ImageViewCreateInfo imageViewCreateInfo;
  imageViewCreateInfo.setImage(*image)
      .setViewType(vk::ImageViewType::e2D)
      .setFormat(format)
      .setComponents(components)
      .setSubresourceRange(subResourceRange);

  return m_device.MakeUnique<vk::raii::ImageView>(m_device.GetDevice(), imageViewCreateInfo);
}
