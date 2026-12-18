/*
 *  Copyright (C) 2005-2018 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#pragma once

#include "Texture.h"
#include "rendering/vulkan/RenderSystemVulkan.h"
#include "rendering/vulkan/VulkanDevice.h"
#include "vulkan/vulkan.hpp"

namespace KODI
{
namespace RENDERING
{
namespace VULKAN
{

//! \brief The format the pixels of \p format are uploaded as, eUndefined if they need converting
vk::Format GetVulkanFormat(KD_TEX_FMT format);

} // namespace VULKAN
} // namespace RENDERING
} // namespace KODI

class CTextureVulkan : public CTexture
{
public:
  CTextureVulkan(unsigned int width = 0, unsigned int height = 0, XB_FMT format = XB_FMT_A8R8G8B8);
  CTextureVulkan(const CTextureVulkan& texture) = delete;
  ~CTextureVulkan() override;

  void CreateTextureObject() override {}
  void DestroyTextureObject() override {}
  void LoadToGPU() override;
  void BindToUnit(unsigned int unit) override {}
  bool SupportsFormat(KD_TEX_FMT textureFormat, KD_TEX_SWIZ textureSwizzle) override;

  /*! \brief Create the image without pixels, for something else to write to
   *
   *  The caller puts the image in the shader read layout once it has written it. Does nothing
   *  if the image exists.
   */
  bool CreateRenderTarget();
  vk::Image GetImage() { return m_image ? **m_image : vk::Image{}; }

  vk::raii::ImageView& GetImageView() { return *m_imageView; }
  //! Changes whenever the image view is recreated, unlike its handle that can be reused
  uint64_t GetImageViewId() const { return m_imageViewId; }

  /*! \brief The descriptor set that draws the texture alone with the texture shader
   *
   *  Created on first use and written again when the image view changed, as it does when the
   *  texture is loaded again. It goes with the texture.
   */
  vk::DescriptorSet GetDescriptorSet();

private:
  KODI::RENDERING::VULKAN::CRenderSystemVulkan* m_renderSystem;

  KODI::RENDERING::VULKAN::CVulkanUnique<vk::raii::Image> m_image;
  KODI::RENDERING::VULKAN::CVulkanUnique<vk::raii::DeviceMemory> m_deviceMemory;
  KODI::RENDERING::VULKAN::CVulkanUnique<vk::raii::ImageView> m_imageView;
  uint64_t m_imageViewId{0};

  // the set is freed to the pool, so it is declared after it
  uint64_t m_descriptorViewId{0};
  KODI::RENDERING::VULKAN::CVulkanUnique<vk::raii::DescriptorPool> m_descriptorPool;
  KODI::RENDERING::VULKAN::CVulkanUnique<vk::raii::DescriptorSet> m_descriptorSet;
};
