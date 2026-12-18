/*
 *  Copyright (C) 2010-2018 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#pragma once

#include "BaseRenderer.h"
#include "VideoScalerVulkan.h"
#include "rendering/vulkan/VulkanDevice.h"

#include <array>
#include <memory>
#include <vector>

#include <vulkan/vulkan_raii.hpp>

class CVideoBuffer;

//! \brief Renders YUV 4:2:0 pictures that are in memory, with three planes or as NV12
class CRendererVulkan : public CBaseRenderer
{
public:
  CRendererVulkan() = default;
  ~CRendererVulkan() override;

  // Registration
  static CBaseRenderer* Create(CVideoBuffer* buffer);
  static bool Register();

  // Player functions
  bool Configure(const VideoPicture& picture, float fps, unsigned int orientation) override;
  bool IsConfigured() override { return m_configured; }
  void AddVideoPicture(const VideoPicture& picture, int index) override;
  void UnInit() override;
  void Update() override;
  void RenderUpdate(
      int index, int index2, bool clear, unsigned int flags, unsigned int alpha) override;
  bool ConfigChanged(const VideoPicture& picture) override;
  bool Flush(bool saveBuffers) override;
  void ReleaseBuffer(int idx) override;
  CRenderInfo GetRenderInfo() override;

  // Feature support
  bool SupportsMultiPassRendering() override { return false; }
  bool Supports(ERENDERFEATURE feature) const override;
  bool Supports(ESCALINGMETHOD method) const override;

protected:
  virtual AVPixelFormat GetPixelFormat(CVideoBuffer& buffer) const;

private:
  struct Buffer
  {
    CVideoBuffer* videoBuffer{nullptr};
    bool loaded{false};
    AVColorSpace colorSpace{AVCOL_SPC_UNSPECIFIED};
    bool fullRange{false};
    //! The sampler the descriptor set was written with
    bool nearest{false};

    std::array<KODI::RENDERING::VULKAN::CVulkanUnique<vk::raii::Image>, 3> images;
    std::array<KODI::RENDERING::VULKAN::CVulkanUnique<vk::raii::DeviceMemory>, 3> memory;
    std::array<KODI::RENDERING::VULKAN::CVulkanUnique<vk::raii::ImageView>, 3> views;

    KODI::RENDERING::VULKAN::CVulkanUnique<vk::raii::DescriptorPool> descriptorPool;
    KODI::RENDERING::VULKAN::CVulkanUnique<vk::raii::DescriptorSet> descriptorSet;
  };

  void CreateImages(Buffer& buffer);
  //! \brief The descriptor set with the sampler of the scaling method, as the plane images are
  void CreateDescriptors(Buffer& buffer);
  void Upload(Buffer& buffer);
  void DeleteImages(Buffer& buffer);

  bool m_configured{false};
  CVideoScalerVulkan m_scaler;
  std::array<Buffer, NUM_BUFFERS> m_buffers;

  KODI::RENDERING::VULKAN::CVulkanUnique<vk::raii::Buffer> m_indexBuffer;
  KODI::RENDERING::VULKAN::CVulkanUnique<vk::raii::DeviceMemory> m_indexBufferMemory;
};
