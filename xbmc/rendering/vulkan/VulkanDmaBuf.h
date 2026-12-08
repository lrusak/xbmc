/*
 *  Copyright (C) 2026 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#pragma once

#include "VulkanDevice.h"

#include <array>
#include <cstdint>
#include <memory>
#include <vector>

#include <vulkan/vulkan_raii.hpp>

namespace KODI
{
namespace RENDERING
{
namespace VULKAN
{

//! \brief What importing a dma-buf needs, requested when the device is created
inline constexpr std::array<const char*, 2> DMABUF_REQUIRED_EXTENSIONS = {
    VK_KHR_EXTERNAL_MEMORY_FD_EXTENSION_NAME,
    VK_EXT_EXTERNAL_MEMORY_DMA_BUF_EXTENSION_NAME,
};

//! \brief Extensions for buffers with a modifier and for acquiring them, enabled if there
inline constexpr std::array<const char*, 3> DMABUF_OPTIONAL_EXTENSIONS = {
    VK_EXT_IMAGE_DRM_FORMAT_MODIFIER_EXTENSION_NAME,
    VK_KHR_IMAGE_FORMAT_LIST_EXTENSION_NAME,
    VK_EXT_QUEUE_FAMILY_FOREIGN_EXTENSION_NAME,
};

//! \brief The exporter doesn't say how the buffer is laid out (DRM_FORMAT_MOD_INVALID)
inline constexpr uint64_t DMABUF_MODIFIER_INVALID = 0x00ffffffffffffffULL;

struct DmaBufPlane
{
  uint32_t offset{0};
  uint32_t pitch{0};
};

//! \brief A decoded picture in a dma-buf, with all of its planes in the one buffer
struct DmaBufDescription
{
  int fd{-1};
  uint32_t width{0};
  uint32_t height{0};
  uint32_t fourcc{0}; //!< DRM_FORMAT_*
  uint64_t modifier{0};
  std::vector<DmaBufPlane> planes;
};

/*!
 \brief The sampler that images of one format are sampled with

 The sampler is an immutable sampler of the descriptor set layout, so the images that a
 CVulkanShader draws all share one of these.
 */
class CVulkanYcbcrSampler
{
public:
  //! \return null if the format is not one the device can sample with a conversion
  static std::shared_ptr<CVulkanYcbcrSampler> Create(CVulkanDevice& device,
                                                     uint32_t fourcc,
                                                     vk::SamplerYcbcrModelConversion model,
                                                     vk::SamplerYcbcrRange range,
                                                     bool nearest = false);

  vk::Sampler GetSampler() const { return **m_sampler; }
  vk::SamplerYcbcrConversion GetConversion() const { return **m_conversion; }
  vk::Format GetFormat() const { return m_format; }

private:
  CVulkanYcbcrSampler() = default;

  vk::Format m_format{vk::Format::eUndefined};
  CVulkanUnique<vk::raii::SamplerYcbcrConversion> m_conversion;
  CVulkanUnique<vk::raii::Sampler> m_sampler;
};

/*!
 \brief A dma-buf imported as an image that is sampled with a Y'CbCr conversion

 The layout of the buffer is taken from the modifier if there is one and the device has
 VK_EXT_image_drm_format_modifier. A buffer without a modifier is imported as a linear image if
 the layout the driver would use for it is the one of the exporter, which is outside of what
 the specification allows but is what drivers without modifiers accept.
 */
class CVulkanDmaBufImage
{
public:
  //! \return null if the device can't import the buffer
  static std::unique_ptr<CVulkanDmaBufImage> Import(CVulkanDevice& device,
                                                    const DmaBufDescription& description,
                                                    std::shared_ptr<CVulkanYcbcrSampler> sampler);

  vk::ImageView GetView() const { return **m_view; }
  vk::Extent2D GetExtent() const { return m_extent; }

  /*!
   \brief The barrier that gives this device the buffer, for the start of every frame that samples it

   The producer writes the buffer outside of this device, so each use has to acquire it again.
   */
  vk::ImageMemoryBarrier GetAcquireBarrier();

private:
  CVulkanDmaBufImage() = default;

  std::shared_ptr<CVulkanYcbcrSampler> m_sampler;
  CVulkanUnique<vk::raii::Image> m_image;
  CVulkanUnique<vk::raii::DeviceMemory> m_memory;
  CVulkanUnique<vk::raii::ImageView> m_view;
  vk::Extent2D m_extent;
  uint32_t m_queueFamilyIndex{0};
  bool m_foreignQueue{false};
  bool m_acquired{false};
};

} // namespace VULKAN
} // namespace RENDERING
} // namespace KODI
