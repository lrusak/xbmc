/*
 *  Copyright (C) 2026 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#pragma once

#include "ShaderTextureVulkan.h"
#include "cores/RetroPlayer/shaders/IShaderLut.h"

#include <memory>

namespace KODI::SHADER
{
class CShaderLutVulkan : public IShaderLut
{
public:
  CShaderLutVulkan(std::string id, std::string path);

  // Implementation of IShaderLut
  bool Create(const ShaderLut& lut) override;
  CTexture* GetTexture() override;
  void ReleaseTexture() override;

  vk::ImageView GetView();
  vk::Sampler GetSampler();

private:
  std::unique_ptr<CTexture> LoadTexture();

  ShaderLut m_lut;
  std::unique_ptr<CTexture> m_texture;
  RENDERING::VULKAN::CVulkanUnique<vk::raii::Sampler> m_sampler;
  bool m_released{false};
};
} // namespace KODI::SHADER
