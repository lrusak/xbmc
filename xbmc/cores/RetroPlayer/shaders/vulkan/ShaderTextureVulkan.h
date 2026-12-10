/*
 *  Copyright (C) 2026 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#pragma once

#include "cores/RetroPlayer/shaders/IShaderTexture.h"
#include "cores/RetroPlayer/shaders/ShaderTypes.h"
#include "rendering/vulkan/VulkanDevice.h"
#include "rendering/vulkan/VulkanRenderTarget.h"

#include <memory>
#include <utility>
#include <vector>

#include <vulkan/vulkan_raii.hpp>

namespace KODI::SHADER
{
//! \brief A texture of the Vulkan passes, with one image view for each framebuffer of the device
class IShaderImageVulkan : public IShaderTexture
{
public:
  virtual vk::ImageView GetView(uint32_t framebufferIndex) const = 0;
};

//! \brief A sampler for how a pass or a look-up texture is read
RENDERING::VULKAN::CVulkanUnique<vk::raii::Sampler> CreateShaderSampler(FilterType filter,
                                                                        WrapType wrap);

//! \brief An image that a pass draws to, with an image for each swapchain image so that frames in
//! flight do not overwrite each other
class CShaderTextureVulkan : public IShaderImageVulkan
{
public:
  CShaderTextureVulkan(unsigned int width, unsigned int height, vk::Format format);
  ~CShaderTextureVulkan() override;

  bool Create();

  // Implementation of IShaderTexture
  float GetWidth() const override { return static_cast<float>(m_width); }
  float GetHeight() const override { return static_cast<float>(m_height); }

  // Implementation of IShaderImageVulkan
  vk::ImageView GetView(uint32_t framebufferIndex) const override;

  const RENDERING::VULKAN::CVulkanRenderTarget& GetTarget() const { return m_target->target; }

  //! \brief A descriptor set of the texture shader, to draw the image of a framebuffer
  vk::DescriptorSet GetDescriptorSet(uint32_t framebufferIndex);

private:
  struct Image
  {
    RENDERING::VULKAN::CVulkanUnique<vk::raii::Image> image;
    RENDERING::VULKAN::CVulkanUnique<vk::raii::DeviceMemory> memory;
    RENDERING::VULKAN::CVulkanUnique<vk::raii::ImageView> view;
  };

  //! The set is freed to the pool, so it is declared after it
  struct Descriptors
  {
    RENDERING::VULKAN::CVulkanUnique<vk::raii::DescriptorPool> pool;
    RENDERING::VULKAN::CVulkanUnique<vk::raii::DescriptorSet> set;
  };

  //! The passes that are recorded for the frame refer to the target until it is submitted
  struct Target : public RENDERING::VULKAN::IVulkanRetirable
  {
    explicit Target(RENDERING::VULKAN::CVulkanRenderTarget&& t) : target(std::move(t)) {}
    RENDERING::VULKAN::CVulkanRenderTarget target;
  };

  RENDERING::VULKAN::CVulkanDevice* m_device;
  unsigned int m_width;
  unsigned int m_height;
  vk::Format m_format;
  std::vector<Image> m_images;
  RENDERING::VULKAN::CVulkanUnique<Target> m_target;
  std::vector<Descriptors> m_descriptors;
};

//! \brief An image that something else owns, like the frame of the core
class CShaderTextureVulkanRef : public IShaderImageVulkan
{
public:
  CShaderTextureVulkanRef(unsigned int width, unsigned int height, vk::ImageView view)
    : m_width(width),
      m_height(height),
      m_view(view)
  {
  }

  float GetWidth() const override { return static_cast<float>(m_width); }
  float GetHeight() const override { return static_cast<float>(m_height); }
  vk::ImageView GetView(uint32_t) const override { return m_view; }

private:
  unsigned int m_width;
  unsigned int m_height;
  vk::ImageView m_view;
};
} // namespace KODI::SHADER
