/*
 *  Copyright (C) 2026 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#include "ShaderLutVulkan.h"

#include "guilib/Texture.h"
#include "guilib/TextureVulkan.h"
#include "utils/log.h"

using namespace KODI::SHADER;

CShaderLutVulkan::CShaderLutVulkan(std::string id, std::string path)
  : IShaderLut(std::move(id), std::move(path))
{
}

bool CShaderLutVulkan::Create(const ShaderLut& lut)
{
  m_lut = lut;
  m_texture = LoadTexture();
  if (!m_texture)
    return false;

  m_sampler = CreateShaderSampler(lut.filterType, lut.wrapType);
  return true;
}

CTexture* CShaderLutVulkan::GetTexture()
{
  if (m_released)
  {
    m_texture = LoadTexture();
    m_released = false;
  }

  return m_texture.get();
}

void CShaderLutVulkan::ReleaseTexture()
{
  m_texture.reset();
  m_released = true;
}

vk::ImageView CShaderLutVulkan::GetView()
{
  auto* texture = static_cast<CTextureVulkan*>(GetTexture());
  return texture ? *texture->GetImageView() : vk::ImageView{};
}

vk::Sampler CShaderLutVulkan::GetSampler()
{
  return **m_sampler;
}

std::unique_ptr<CTexture> CShaderLutVulkan::LoadTexture()
{
  std::unique_ptr<CTexture> texture = CTexture::LoadFromFile(m_lut.path);
  if (!texture)
  {
    CLog::LogF(LOGERROR, "couldn't open the LUT {}", m_lut.path);
    return {};
  }

  texture->LoadToGPU();
  return texture;
}
