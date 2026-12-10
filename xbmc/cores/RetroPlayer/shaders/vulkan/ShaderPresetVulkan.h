/*
 *  Copyright (C) 2026 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#pragma once

#include "cores/RetroPlayer/shaders/ShaderPreset.h"

namespace KODI::SHADER
{
//! \brief A preset of slang passes, which are drawn to the intermediate images by the device
class CShaderPresetVulkan : public CShaderPreset
{
public:
  explicit CShaderPresetVulkan(RETRO::CRenderContext& context,
                               unsigned int videoWidth = 0,
                               unsigned int videoHeight = 0);

protected:
  // Implementation of CShaderPreset
  bool CreateShaders() override;
  bool CreateLayouts() override { return true; }
  bool CreateBuffers() override { return true; }
  bool CreateShaderTextures() override;
  bool CreateSamplers() override { return true; }
  void RenderShader(IShader& shader,
                    IShaderTexture& sourceTexture,
                    IShaderTexture& targetTexture) override;
};
} // namespace KODI::SHADER
