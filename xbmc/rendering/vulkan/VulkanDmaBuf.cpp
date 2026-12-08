/*
 *  Copyright (C) 2026 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#include "VulkanDmaBuf.h"

#include "VulkanResources.h"
#include "utils/log.h"

#include <array>
#include <bit>
#include <optional>

#include <unistd.h>

using namespace KODI::RENDERING::VULKAN;

namespace
{
constexpr uint32_t FourCC(char a, char b, char c, char d)
{
  return static_cast<uint32_t>(a) | static_cast<uint32_t>(b) << 8 | static_cast<uint32_t>(c) << 16 |
         static_cast<uint32_t>(d) << 24;
}

constexpr uint32_t DRM_FORMAT_NV12 = FourCC('N', 'V', '1', '2');
constexpr uint32_t DRM_FORMAT_P010 = FourCC('P', '0', '1', '0');

std::optional<vk::Format> GetVulkanFormat(uint32_t fourcc)
{
  switch (fourcc)
  {
    case DRM_FORMAT_NV12:
      return vk::Format::eG8B8R82Plane420Unorm;
    case DRM_FORMAT_P010:
      return vk::Format::eG10X6B10X6R10X62Plane420Unorm3Pack16;
    default:
      return std::nullopt;
  }
}
} // namespace

std::shared_ptr<CVulkanYcbcrSampler> CVulkanYcbcrSampler::Create(
    CVulkanDevice& device,
    uint32_t fourcc,
    vk::SamplerYcbcrModelConversion model,
    vk::SamplerYcbcrRange range,
    bool nearest)
{
  const auto format = GetVulkanFormat(fourcc);
  if (!format || !device.GetCapabilities().GetFeatures().samplerYcbcrConversion)
    return nullptr;

  auto& physicalDevice = device.GetPhysicalDevice();

  // an image of any of the layouts that can be imported has to be sampled with it, so it only
  // uses what all of them offer
  const auto formatProperties = physicalDevice.getFormatProperties(*format);
  vk::FormatFeatureFlags features = formatProperties.linearTilingFeatures;
  if (!(features & vk::FormatFeatureFlagBits::eSampledImage))
    return nullptr;

  if (device.GetCapabilities().IsEnabled(VK_EXT_IMAGE_DRM_FORMAT_MODIFIER_EXTENSION_NAME))
  {
    vk::DrmFormatModifierPropertiesListEXT modifierList;
    vk::FormatProperties2 properties2;
    properties2.pNext = &modifierList;
    const auto query = [&]
    {
      physicalDevice.getDispatcher()->vkGetPhysicalDeviceFormatProperties2(
          *physicalDevice, static_cast<VkFormat>(*format),
          reinterpret_cast<VkFormatProperties2*>(&properties2));
    };
    query();
    std::vector<vk::DrmFormatModifierPropertiesEXT> modifiers(modifierList.drmFormatModifierCount);
    modifierList.pDrmFormatModifierProperties = modifiers.data();
    query();
    for (const auto& modifier : modifiers)
    {
      if (modifier.drmFormatModifierTilingFeatures & vk::FormatFeatureFlagBits::eSampledImage)
        features &= modifier.drmFormatModifierTilingFeatures;
    }
  }

  if (!(features & (vk::FormatFeatureFlagBits::eMidpointChromaSamples |
                    vk::FormatFeatureFlagBits::eCositedChromaSamples)))
    return nullptr;

  // the position of the chroma samples is not the same on every driver
  const vk::ChromaLocation chromaLocation =
      (features & vk::FormatFeatureFlagBits::eMidpointChromaSamples)
          ? vk::ChromaLocation::eMidpoint
          : vk::ChromaLocation::eCositedEven;
  const vk::Filter filter =
      !nearest && (features & vk::FormatFeatureFlagBits::eSampledImageYcbcrConversionLinearFilter)
          ? vk::Filter::eLinear
          : vk::Filter::eNearest;

  try
  {
    std::shared_ptr<CVulkanYcbcrSampler> result(new CVulkanYcbcrSampler);
    result->m_format = *format;

    vk::SamplerYcbcrConversionCreateInfo conversionInfo;
    conversionInfo.setFormat(*format)
        .setYcbcrModel(model)
        .setYcbcrRange(range)
        .setXChromaOffset(chromaLocation)
        .setYChromaOffset(chromaLocation)
        .setChromaFilter(filter);
    result->m_conversion =
        device.MakeUnique<vk::raii::SamplerYcbcrConversion>(device.GetDevice(), conversionInfo);

    vk::StructureChain<vk::SamplerCreateInfo, vk::SamplerYcbcrConversionInfo> samplerInfo;
    samplerInfo.get<vk::SamplerCreateInfo>()
        .setMagFilter(filter)
        .setMinFilter(filter)
        .setMipmapMode(vk::SamplerMipmapMode::eNearest)
        .setAddressModeU(vk::SamplerAddressMode::eClampToEdge)
        .setAddressModeV(vk::SamplerAddressMode::eClampToEdge)
        .setAddressModeW(vk::SamplerAddressMode::eClampToEdge);
    samplerInfo.get<vk::SamplerYcbcrConversionInfo>().setConversion(**result->m_conversion);
    result->m_sampler = device.MakeUnique<vk::raii::Sampler>(
        device.GetDevice(), samplerInfo.get<vk::SamplerCreateInfo>());
    return result;
  }
  catch (const vk::SystemError& err)
  {
    CLog::LogF(LOGDEBUG, "the sampler is not created: {}", err.what());
    return nullptr;
  }
}

std::unique_ptr<CVulkanDmaBufImage> CVulkanDmaBufImage::Import(
    CVulkanDevice& device,
    const DmaBufDescription& description,
    std::shared_ptr<CVulkanYcbcrSampler> sampler)
{
  const auto format = GetVulkanFormat(description.fourcc);
  if (!format || !sampler || sampler->GetFormat() != *format || description.planes.empty() ||
      description.planes.size() > 4)
  {
    CLog::LogF(LOGDEBUG, "the format {:#x} is not supported", description.fourcc);
    return nullptr;
  }

  auto& capabilities = device.GetCapabilities();
  for (const char* extension : DMABUF_REQUIRED_EXTENSIONS)
  {
    if (!capabilities.IsEnabled(extension))
    {
      CLog::LogF(LOGDEBUG, "the device can't import dma-bufs, {} is missing", extension);
      return nullptr;
    }
  }
  if (!capabilities.GetFeatures().samplerYcbcrConversion)
  {
    CLog::LogF(LOGDEBUG, "the device can't import dma-bufs, it has no Y'CbCr conversion");
    return nullptr;
  }

  auto& physicalDevice = device.GetPhysicalDevice();
  auto& vkDevice = device.GetDevice();

  const uint64_t modifier = description.modifier == DMABUF_MODIFIER_INVALID ? DMABUF_MODIFIER_LINEAR
                                                                            : description.modifier;

  // the device has to sample the modifier, with this many planes
  vk::DrmFormatModifierPropertiesListEXT modifierList;
  vk::FormatProperties2 formatProperties;
  formatProperties.pNext = &modifierList;
  const auto queryFormat = [&]
  {
    physicalDevice.getDispatcher()->vkGetPhysicalDeviceFormatProperties2(
        *physicalDevice, static_cast<VkFormat>(*format),
        reinterpret_cast<VkFormatProperties2*>(&formatProperties));
  };
  queryFormat();
  std::vector<vk::DrmFormatModifierPropertiesEXT> modifiers(modifierList.drmFormatModifierCount);
  modifierList.pDrmFormatModifierProperties = modifiers.data();
  queryFormat();

  bool found = false;
  for (const auto& properties : modifiers)
  {
    if (properties.drmFormatModifier == modifier &&
        properties.drmFormatModifierPlaneCount == description.planes.size() &&
        (properties.drmFormatModifierTilingFeatures & vk::FormatFeatureFlagBits::eSampledImage))
      found = true;
  }
  if (!found)
  {
    CLog::LogF(LOGDEBUG, "the modifier {:#x} of {:#x} is not supported", modifier,
               description.fourcc);
    return nullptr;
  }

  try
  {
    std::unique_ptr<CVulkanDmaBufImage> result(new CVulkanDmaBufImage);
    result->m_extent = vk::Extent2D(description.width, description.height);
    result->m_queueFamilyIndex = device.GetGraphicsQueueFamilyIndex();
    result->m_foreignQueue = capabilities.IsEnabled(VK_EXT_QUEUE_FAMILY_FOREIGN_EXTENSION_NAME);

    result->m_sampler = std::move(sampler);

    std::vector<vk::SubresourceLayout> layouts;
    for (const DmaBufPlane& plane : description.planes)
      layouts.emplace_back(plane.offset, 0, plane.pitch, 0, 0);

    vk::StructureChain<vk::PhysicalDeviceImageFormatInfo2,
                       vk::PhysicalDeviceExternalImageFormatInfo,
                       vk::PhysicalDeviceImageDrmFormatModifierInfoEXT>
        formatInfo;
    formatInfo.get<vk::PhysicalDeviceImageFormatInfo2>()
        .setFormat(*format)
        .setType(vk::ImageType::e2D)
        .setTiling(vk::ImageTiling::eDrmFormatModifierEXT)
        .setUsage(vk::ImageUsageFlagBits::eSampled);
    formatInfo.get<vk::PhysicalDeviceExternalImageFormatInfo>().setHandleType(
        vk::ExternalMemoryHandleTypeFlagBits::eDmaBufEXT);
    formatInfo.get<vk::PhysicalDeviceImageDrmFormatModifierInfoEXT>()
        .setDrmFormatModifier(modifier)
        .setSharingMode(vk::SharingMode::eExclusive);
    const auto formatProperties =
        physicalDevice.getImageFormatProperties2<vk::ImageFormatProperties2,
                                                 vk::ExternalImageFormatProperties>(
            formatInfo.get<vk::PhysicalDeviceImageFormatInfo2>());
    if (!(formatProperties.get<vk::ExternalImageFormatProperties>()
              .externalMemoryProperties.externalMemoryFeatures &
          vk::ExternalMemoryFeatureFlagBits::eImportable))
    {
      CLog::LogF(LOGDEBUG, "the device can't import {:#x} with the modifier {:#x}",
                 description.fourcc, modifier);
      return nullptr;
    }

    vk::StructureChain<vk::ImageCreateInfo, vk::ExternalMemoryImageCreateInfo,
                       vk::ImageDrmFormatModifierExplicitCreateInfoEXT>
        imageInfo;
    imageInfo.get<vk::ImageCreateInfo>()
        .setImageType(vk::ImageType::e2D)
        .setFormat(*format)
        .setExtent({description.width, description.height, 1})
        .setMipLevels(1)
        .setArrayLayers(1)
        .setSamples(vk::SampleCountFlagBits::e1)
        .setTiling(vk::ImageTiling::eDrmFormatModifierEXT)
        .setUsage(vk::ImageUsageFlagBits::eSampled)
        .setSharingMode(vk::SharingMode::eExclusive)
        .setInitialLayout(vk::ImageLayout::eUndefined);
    imageInfo.get<vk::ExternalMemoryImageCreateInfo>().setHandleTypes(
        vk::ExternalMemoryHandleTypeFlagBits::eDmaBufEXT);
    imageInfo.get<vk::ImageDrmFormatModifierExplicitCreateInfoEXT>()
        .setDrmFormatModifier(modifier)
        .setPlaneLayouts(layouts);
    result->m_image =
        device.MakeUnique<vk::raii::Image>(vkDevice, imageInfo.get<vk::ImageCreateInfo>());

    const auto requirements = result->m_image->getMemoryRequirements();
    const auto fdProperties = vkDevice.getMemoryFdPropertiesKHR(
        vk::ExternalMemoryHandleTypeFlagBits::eDmaBufEXT, description.fd);
    const uint32_t typeBits = requirements.memoryTypeBits & fdProperties.memoryTypeBits;
    if (typeBits == 0)
    {
      CLog::LogF(LOGDEBUG, "no memory type takes the buffer");
      return nullptr;
    }

    // the driver takes the descriptor it is given, so it gets its own
    const int fd = dup(description.fd);
    if (fd < 0)
      return nullptr;

    vk::StructureChain<vk::MemoryAllocateInfo, vk::ImportMemoryFdInfoKHR,
                       vk::MemoryDedicatedAllocateInfo>
        allocateInfo;
    allocateInfo.get<vk::MemoryAllocateInfo>()
        .setAllocationSize(requirements.size)
        .setMemoryTypeIndex(static_cast<uint32_t>(std::countr_zero(typeBits)));
    allocateInfo.get<vk::ImportMemoryFdInfoKHR>()
        .setHandleType(vk::ExternalMemoryHandleTypeFlagBits::eDmaBufEXT)
        .setFd(fd);
    allocateInfo.get<vk::MemoryDedicatedAllocateInfo>().setImage(**result->m_image);

    try
    {
      result->m_memory = device.MakeUnique<vk::raii::DeviceMemory>(
          vkDevice, allocateInfo.get<vk::MemoryAllocateInfo>());
    }
    catch (...)
    {
      close(fd);
      throw;
    }
    result->m_image->bindMemory(**result->m_memory, 0);

    vk::StructureChain<vk::ImageViewCreateInfo, vk::SamplerYcbcrConversionInfo> viewInfo;
    viewInfo.get<vk::ImageViewCreateInfo>()
        .setImage(**result->m_image)
        .setViewType(vk::ImageViewType::e2D)
        .setFormat(*format)
        .setSubresourceRange({vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1});
    viewInfo.get<vk::SamplerYcbcrConversionInfo>().setConversion(
        result->m_sampler->GetConversion());
    result->m_view =
        device.MakeUnique<vk::raii::ImageView>(vkDevice, viewInfo.get<vk::ImageViewCreateInfo>());

    return result;
  }
  catch (const vk::SystemError& err)
  {
    CLog::LogF(LOGDEBUG, "the dma-buf is not imported: {}", err.what());
    return nullptr;
  }
}

vk::ImageMemoryBarrier CVulkanDmaBufImage::GetAcquireBarrier()
{
  // the first use takes the layout, later ones only make what the producer wrote visible
  vk::ImageMemoryBarrier barrier;
  barrier
      .setOldLayout(m_acquired ? vk::ImageLayout::eShaderReadOnlyOptimal
                               : vk::ImageLayout::eUndefined)
      .setNewLayout(vk::ImageLayout::eShaderReadOnlyOptimal)
      .setSrcQueueFamilyIndex(m_foreignQueue ? VK_QUEUE_FAMILY_FOREIGN_EXT
                                             : VK_QUEUE_FAMILY_IGNORED)
      .setDstQueueFamilyIndex(m_foreignQueue ? m_queueFamilyIndex : VK_QUEUE_FAMILY_IGNORED)
      .setImage(**m_image)
      .setSubresourceRange({vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1})
      .setDstAccessMask(vk::AccessFlagBits::eShaderRead);
  m_acquired = true;
  return barrier;
}
