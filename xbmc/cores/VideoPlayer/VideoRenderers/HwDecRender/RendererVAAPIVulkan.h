/*
 *  Copyright (C) 2026 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#pragma once

#include "cores/VideoPlayer/Buffers/DmaBufIdentityCache.h"
#include "cores/VideoPlayer/DVDCodecs/Video/VAAPI.h"
#include "cores/VideoPlayer/VideoRenderers/BaseRenderer.h"
#include "cores/VideoPlayer/VideoRenderers/VideoScalerVulkan.h"
#include "rendering/vulkan/VulkanDmaBuf.h"
#include "rendering/vulkan/VulkanShader.h"

#include <array>
#include <map>
#include <memory>
#include <vector>

#include <va/va.h>

namespace VAAPI
{
class IVaapiWinSystem;
class CVaapiRenderPicture;
} // namespace VAAPI

/*!
 \brief Draws VAAPI surfaces with Vulkan by importing them as dma-bufs

 The sampler returns the planes as they are, the matrix of the picture's color space is applied
 in the shader, so the picture is drawn the way the GL renderers draw it.
 */
class CRendererVAAPIVulkan : public CBaseRenderer
{
public:
  CRendererVAAPIVulkan() = default;
  ~CRendererVAAPIVulkan() override;

  static CBaseRenderer* Create(CVideoBuffer* buffer);

  /*!
   \brief Find out what can be imported and register the renderer
   \param general set if NV12 can be imported
   \param deepColor set if P010 can be imported
   */
  static void Register(VAAPI::IVaapiWinSystem* winSystem,
                       VADisplay vaDpy,
                       bool& general,
                       bool& deepColor);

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

  bool SupportsMultiPassRendering() override { return false; }
  bool Supports(ERENDERFEATURE feature) const override;
  bool Supports(ESCALINGMETHOD method) const override;

private:
  //! \brief What draws the surfaces of one format: they share the sampler of the shader
  struct Format
  {
    std::shared_ptr<KODI::RENDERING::VULKAN::CVulkanYcbcrSampler> sampler;
    std::unique_ptr<KODI::RENDERING::VULKAN::CVulkanShader> shader;
  };

  //! \brief An imported surface with its descriptors
  struct Surface
  {
    Format* format{nullptr};
    std::unique_ptr<KODI::RENDERING::VULKAN::CVulkanDmaBufImage> image;
    KODI::RENDERING::VULKAN::CVulkanUnique<vk::raii::DescriptorPool> pool;
    KODI::RENDERING::VULKAN::CVulkanUnique<vk::raii::DescriptorSet> set;
  };

  struct Buffer
  {
    CVideoBuffer* videoBuffer{nullptr};
    Surface* surface{nullptr};
    AVColorSpace colorSpace{AVCOL_SPC_UNSPECIFIED};
    bool fullRange{false};
    AVPixelFormat format{AV_PIX_FMT_NONE};
  };

  //! \brief The imported surface of the picture, null if it can't be imported
  Surface* GetSurface(VAAPI::CVaapiRenderPicture& picture);
  Format* GetFormat(uint32_t fourcc);
  void ReleaseSurfaces();

  bool m_configured{false};
  CVideoScalerVulkan m_scaler;
  //! The filter of the samplers in m_formats
  bool m_nearest{false};
  AVPixelFormat m_format{AV_PIX_FMT_NONE};
  std::array<Buffer, NUM_BUFFERS> m_buffers;

  // one imported image for each surface of the decoder
  DRMPRIME::CDmaBufIdentityCache m_cache{NUM_BUFFERS * 3, "vaapi-vulkan"};
  std::map<uint32_t, Format> m_formats;
  std::vector<std::unique_ptr<Surface>> m_surfaces;
  std::vector<size_t> m_free;

  KODI::RENDERING::VULKAN::CVulkanUnique<vk::raii::Buffer> m_indexBuffer;
  KODI::RENDERING::VULKAN::CVulkanUnique<vk::raii::DeviceMemory> m_indexBufferMemory;
};
