/*
 *  Copyright (C) 2026 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#pragma once

#include "../../AddonBase.h"
#include "../../c-api/gui/definitions.h"
#include "../../c-api/gui/vulkan.h"

#ifdef __cplusplus

#include <cstdint>
#include <string>
#include <vector>

namespace kodi
{
namespace gui
{
namespace vulkan
{

//==============================================================================
/// @defgroup cpp_kodi_gui_vulkan_Defs_ShaderStage enum ShaderStage
/// @ingroup cpp_kodi_gui_vulkan
/// @brief **The stage of a shader**\n
/// Used by @ref kodi::gui::vulkan::CompileGlsl().
///
///@{
enum class ShaderStage
{
  /// @brief Vertex shader
  VERTEX = KODI_VULKAN_SHADER_STAGE_VERTEX,

  /// @brief Fragment shader
  FRAGMENT = KODI_VULKAN_SHADER_STAGE_FRAGMENT,

  /// @brief Compute shader
  COMPUTE = KODI_VULKAN_SHADER_STAGE_COMPUTE
};
///@}
//------------------------------------------------------------------------------

//==============================================================================
/// @ingroup cpp_kodi_gui_vulkan
/// @brief Compile GLSL to SPIR-V with the shader compiler of Kodi.
///
/// With this an add-on doesn't need a compiler of its own to make its shaders at
/// run time. It has the header @ref kodi/gui/vulkan/Shader.h
/// "#include <kodi/gui/vulkan/Shader.h>" be included to enjoy it.
///
/// @note Only to be called from the functions of the add-on instance, like
/// `Init()` and `Render()` of a visualization, as the compiler is not thread
/// safe. The result is not cached by Kodi.
///
/// @param[in] source The GLSL source for Vulkan (`#version 450`), with the
///                   `#version` line
/// @param[in] name The name that the messages of the compiler use
/// @param[in] stage The stage of the shader
/// @param[out] log The messages of the compiler, if not `nullptr`
/// @return The SPIR-V, empty if the shader doesn't compile or if Kodi does not
///         render with Vulkan
///
inline std::vector<uint32_t> ATTR_DLL_LOCAL CompileGlsl(const std::string& source,
                                                        const std::string& name,
                                                        ShaderStage stage,
                                                        std::string* log = nullptr)
{
  using namespace ::kodi::addon;
  auto* table = CPrivateBase::m_interface->toKodi->kodi_gui->vulkan;
  KODI_HANDLE kodiBase = CPrivateBase::m_interface->toKodi->kodiBase;

  std::vector<uint32_t> spirv;
  if (!table)
    return spirv;

  KODI_GUI_VULKAN_SHADER_HANDLE shader = table->compile_glsl(
      kodiBase, source.c_str(), name.c_str(), static_cast<KODI_VULKAN_SHADER_STAGE>(stage));
  if (!shader)
    return spirv;

  size_t words = 0;
  const uint32_t* code = table->shader_get_code(kodiBase, shader, &words);
  if (code)
    spirv.assign(code, code + words);
  if (log)
  {
    const char* messages = table->shader_get_log(kodiBase, shader);
    *log = messages ? messages : "";
  }
  table->shader_release(kodiBase, shader);
  return spirv;
}
//------------------------------------------------------------------------------

} // namespace vulkan
} // namespace gui
} // namespace kodi

#endif /* __cplusplus */
