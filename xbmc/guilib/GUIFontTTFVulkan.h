/*
 *  Copyright (C) 2005-2018 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#pragma once

#include "GUIFontTTF.h"
#include "TextureVulkan.h"
#include "rendering/vulkan/RenderSystemVulkan.h"
#include "rendering/vulkan/VertexBuffer.h"
#include "rendering/vulkan/VulkanDevice.h"

#include <array>
#include <memory>
#include <string>
#include <utility>
#include <vector>

class CGUIFontTTFVulkan : public CGUIFontTTF
{
public:
  explicit CGUIFontTTFVulkan(const std::string& strFileName);
  CGUIFontTTFVulkan() = delete;
  ~CGUIFontTTFVulkan() override;

  bool FirstBegin() override;
  void LastEnd() override;

  CVertexBuffer CreateVertexBuffer(const std::vector<SVertex>& vertices) const override;
  void DestroyVertexBuffer(CVertexBuffer& bufferHandle) const override;

protected:
  std::unique_ptr<CTexture> ReallocTexture(unsigned int& newHeight) override;
  bool CopyCharToTexture(const uint8_t* pixels,
                         unsigned int pitch,
                         unsigned int x1,
                         unsigned int y1,
                         unsigned int x2,
                         unsigned int y2) override;
  void DeleteHardwareTexture() override;

private:
  struct GpuTexture;

  bool UpdateGpuTexture();

  KODI::RENDERING::VULKAN::CRenderSystemVulkan* m_renderSystem;
  KODI::RENDERING::VULKAN::CVulkanDevice& m_device;

  // the glyph texture on the GPU, rebuilt from m_texture whenever it changes
  std::unique_ptr<GpuTexture> m_gpuTexture;
  bool m_textureDirty{true};

  // replaced textures stay alive until the frame that may still draw with them is done
  std::vector<std::pair<uint64_t, std::unique_ptr<GpuTexture>>> m_retiredTextures;

  KODI::RENDERING::VULKAN::CVulkanUnique<vk::raii::Buffer> m_indexBuffer;
  KODI::RENDERING::VULKAN::CVulkanUnique<vk::raii::DeviceMemory> m_indexBufferMemory;
};
