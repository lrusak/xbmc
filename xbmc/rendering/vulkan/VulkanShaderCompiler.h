/*
 *  Copyright (C) 2026 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include <vulkan/vulkan_raii.hpp>

namespace shaderc
{
class Compiler;
}

namespace KODI
{
namespace RENDERING
{
namespace VULKAN
{

/*!
 \brief Compiles the GLSL in system/shaders/vulkan to SPIR-V

 Variants of a shader are selected with defines, as for the GL shaders. The SPIR-V of a
 variant is cached in the temp directory by a hash of the preprocessed source, so the
 compiler only runs for a shader that changed.
 */
class CVulkanShaderCompiler
{
public:
  //! \param apiVersion the version of the device the shaders are for
  explicit CVulkanShaderCompiler(uint32_t apiVersion);
  ~CVulkanShaderCompiler();

  //! \return the SPIR-V, empty if the shader doesn't compile
  std::vector<uint32_t> Compile(const std::string& file,
                                vk::ShaderStageFlagBits stage,
                                const std::vector<std::string>& defines);

  /*!
   * \brief Compile GLSL that is not one of the shaders of the system
   * \param name the name of the source for the messages
   * \param messages receives the messages of the compiler if not nullptr
   * \return the SPIR-V, empty if the shader doesn't compile, with the reason in the log
   */
  std::vector<uint32_t> CompileSource(const std::string& source,
                                      const std::string& name,
                                      vk::ShaderStageFlagBits stage,
                                      std::string* messages = nullptr);

  /*!
   * \brief Resolve the macros and the conditionals of GLSL that CompileSource compiles
   * \return the text that is compiled, empty if it can't be preprocessed
   */
  std::string PreprocessSource(const std::string& source,
                               const std::string& name,
                               vk::ShaderStageFlagBits stage);

private:
  uint32_t m_apiVersion;
  std::unique_ptr<shaderc::Compiler> m_compiler;
};

} // namespace VULKAN
} // namespace RENDERING
} // namespace KODI
