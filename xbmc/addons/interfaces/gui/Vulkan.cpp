/*
 *  Copyright (C) 2026 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#include "Vulkan.h"

#include "ServiceBroker.h"
#include "addons/binary-addons/AddonDll.h"
#include "addons/interfaces/AddonBase.h"
#include "addons/kodi-dev-kit/include/kodi/c-api/gui/definitions.h"
#include "rendering/RenderSystem.h"
#include "windowing/WinSystem.h"

#if defined(HAS_VULKAN)
#include "rendering/vulkan/RenderSystemVulkan.h"
#endif

#include <string>
#include <vector>

namespace
{
//! What a KODI_GUI_VULKAN_SHADER_HANDLE points to
struct CompiledShader
{
  std::vector<uint32_t> spirv;
  std::string log;
};
} // namespace

namespace ADDON
{

void Interface_GUIVulkan::Init(AddonGlobalInterface* addonInterface)
{
  addonInterface->toKodi->kodi_gui->vulkan = new AddonToKodiFuncTable_kodi_gui_vulkan();

  addonInterface->toKodi->kodi_gui->vulkan->compile_glsl = compile_glsl;
  addonInterface->toKodi->kodi_gui->vulkan->shader_get_code = shader_get_code;
  addonInterface->toKodi->kodi_gui->vulkan->shader_get_log = shader_get_log;
  addonInterface->toKodi->kodi_gui->vulkan->shader_release = shader_release;
}

void Interface_GUIVulkan::DeInit(AddonGlobalInterface* addonInterface)
{
  delete addonInterface->toKodi->kodi_gui->vulkan;
  addonInterface->toKodi->kodi_gui->vulkan = nullptr;
}

KODI_GUI_VULKAN_SHADER_HANDLE Interface_GUIVulkan::compile_glsl(KODI_HANDLE kodiBase,
                                                                const char* source,
                                                                const char* name,
                                                                KODI_VULKAN_SHADER_STAGE stage)
{
#if defined(HAS_VULKAN)
  auto* renderSystem = dynamic_cast<KODI::RENDERING::VULKAN::CRenderSystemVulkan*>(
      CServiceBroker::GetWinSystem()->GetRenderSystem());
  if (!renderSystem || !source || !name)
    return nullptr;

  vk::ShaderStageFlagBits vkStage;
  switch (stage)
  {
    case KODI_VULKAN_SHADER_STAGE_VERTEX:
      vkStage = vk::ShaderStageFlagBits::eVertex;
      break;
    case KODI_VULKAN_SHADER_STAGE_FRAGMENT:
      vkStage = vk::ShaderStageFlagBits::eFragment;
      break;
    case KODI_VULKAN_SHADER_STAGE_COMPUTE:
      vkStage = vk::ShaderStageFlagBits::eCompute;
      break;
    default:
      return nullptr;
  }

  auto* shader = new CompiledShader();
  shader->spirv = renderSystem->CompileGlsl(source, name, vkStage, &shader->log);
  return shader;
#else
  return nullptr;
#endif
}

const uint32_t* Interface_GUIVulkan::shader_get_code(KODI_HANDLE kodiBase,
                                                     KODI_GUI_VULKAN_SHADER_HANDLE shader,
                                                     size_t* words)
{
  if (!shader)
    return nullptr;

  const auto* compiled = static_cast<CompiledShader*>(shader);
  if (words)
    *words = compiled->spirv.size();
  return compiled->spirv.empty() ? nullptr : compiled->spirv.data();
}

const char* Interface_GUIVulkan::shader_get_log(KODI_HANDLE kodiBase,
                                                KODI_GUI_VULKAN_SHADER_HANDLE shader)
{
  return shader ? static_cast<CompiledShader*>(shader)->log.c_str() : "";
}

void Interface_GUIVulkan::shader_release(KODI_HANDLE kodiBase, KODI_GUI_VULKAN_SHADER_HANDLE shader)
{
  delete static_cast<CompiledShader*>(shader);
}

} // namespace ADDON
