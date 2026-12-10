/*
 *  Copyright (C) 2026 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#include "ShaderPresetVulkan.h"

#include "ServiceBroker.h"
#include "ShaderLutVulkan.h"
#include "ShaderTextureVulkan.h"
#include "ShaderVulkan.h"
#include "guilib/Texture.h"
#include "rendering/vulkan/RenderSystemVulkan.h"
#include "utils/log.h"

using namespace KODI;
using namespace KODI::SHADER;

CShaderPresetVulkan::CShaderPresetVulkan(RETRO::CRenderContext& context,
                                         unsigned int videoWidth,
                                         unsigned int videoHeight)
  : CShaderPreset(context, videoWidth, videoHeight)
{
}

bool CShaderPresetVulkan::CreateShaders()
{
  std::vector<std::shared_ptr<IShaderLut>> luts;

  if (!m_passes.empty())
  {
    for (const ShaderLut& lut : m_passes[0].luts)
    {
      auto presetLut = std::make_shared<CShaderLutVulkan>(lut.strId, lut.path);
      if (presetLut->Create(lut))
        luts.emplace_back(std::move(presetLut));
    }
  }
  m_luts = luts;

  const auto numPasses = static_cast<unsigned int>(m_passes.size());
  for (unsigned int passIdx = 0; passIdx < numPasses; ++passIdx)
  {
    const ShaderPass& pass = m_passes[passIdx];

    auto shader = std::make_unique<CShaderVulkan>();
    if (!shader->Create(passIdx, pass.alias, pass.sourcePath, pass.vertexSource,
                        GetShaderParameters(pass.parameters), luts, pass.frameCountMod))
    {
      CLog::LogF(LOGERROR, "failed to create the shader: preset={}, pass={}, shader={}",
                 m_presetPath, passIdx, pass.sourcePath);
      return false;
    }

    shader->SetSampling(pass.filterType, pass.wrapType);
    m_pShaders.push_back(std::move(shader));
  }

  return true;
}

bool CShaderPresetVulkan::CreateShaderTextures()
{
  DisposeShaderTextures();

  m_bTexturesNeedSizeUpdate = false;

  float2 prevSize = m_videoSize;
  float2 prevTextureSize = m_videoSize;

  const auto numPasses = static_cast<unsigned int>(m_passes.size());
  for (unsigned int passIdx = 0; passIdx < numPasses; ++passIdx)
  {
    const ShaderPass& pass = m_passes[passIdx];

    float2 scaledSize;
    CalculateScaledSize(pass, prevSize, scaledSize);
    const float2 textureSize = scaledSize;

    if (passIdx + 1 == numPasses)
    {
      // the last pass draws at the resolution of the output
      scaledSize = m_outputSize;
    }
    else
    {
      vk::Format format = vk::Format::eR8G8B8A8Unorm;
      if (pass.fbo.floatFramebuffer)
        format = vk::Format::eR32G32B32A32Sfloat;
      else if (pass.fbo.sRgbFramebuffer)
        format = vk::Format::eR8G8B8A8Srgb;

      auto texture =
          std::make_unique<CShaderTextureVulkan>(static_cast<unsigned int>(textureSize.x),
                                                 static_cast<unsigned int>(textureSize.y), format);
      if (!texture->Create())
        return false;

      m_pShaderTextures.emplace_back(std::move(texture));
    }

    m_pShaders[passIdx]->SetSizes(scaledSize, prevSize, prevTextureSize);

    prevSize = scaledSize;
    prevTextureSize = textureSize;
  }

  UpdateMVPs();
  return true;
}

void CShaderPresetVulkan::RenderShader(IShader& shader,
                                       IShaderTexture& sourceTexture,
                                       IShaderTexture& targetTexture)
{
  auto& device =
      static_cast<RENDERING::VULKAN::CRenderSystemVulkan*>(CServiceBroker::GetRenderSystem())
          ->GetDevice();

  device.BeginOffscreenPass(static_cast<CShaderTextureVulkan&>(targetTexture).GetTarget(),
                            device.GetImageIndex());
  shader.Render(sourceTexture, targetTexture);
  device.EndOffscreenPass();
}
