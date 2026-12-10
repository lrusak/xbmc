/*
 *  Copyright (C) 2026 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#include "VulkanShaderCompiler.h"

#include "filesystem/Directory.h"
#include "filesystem/File.h"
#include "utils/Digest.h"
#include "utils/log.h"

#include <algorithm>
#include <chrono>
#include <memory>
#include <string_view>
#include <vector>

#include <fmt/format.h>
#include <shaderc/shaderc.hpp>

using namespace KODI::RENDERING::VULKAN;

namespace
{
constexpr std::string_view SHADER_DIRECTORY = "special://xbmc/system/shaders/vulkan/";
constexpr std::string_view CACHE_DIRECTORY = "special://temp/shaders/vulkan/";

bool LoadFile(const std::string& path, std::string& contents)
{
  XFILE::CFile file;
  std::vector<uint8_t> buffer;
  if (file.LoadFile(path, buffer) < 0)
    return false;

  contents.assign(buffer.begin(), buffer.end());
  return true;
}

//! \brief Resolves #include in the shader directory
class CIncluder : public shaderc::CompileOptions::IncluderInterface
{
public:
  shaderc_include_result* GetInclude(const char* requestedSource,
                                     shaderc_include_type type,
                                     const char* requestingSource,
                                     size_t includeDepth) override
  {
    auto data = std::make_unique<Result>();
    data->name = requestedSource;
    if (!LoadFile(fmt::format("{}{}", SHADER_DIRECTORY, data->name), data->content))
    {
      data->content = fmt::format("cannot open {}", data->name);
      data->name.clear();
    }

    data->result = {data->name.c_str(), data->name.size(), data->content.c_str(),
                    data->content.size(), data.get()};
    shaderc_include_result* result = &data->result;
    m_results.emplace_back(std::move(data));
    return result;
  }

  void ReleaseInclude(shaderc_include_result* result) override
  {
    std::erase_if(m_results, [result](const std::unique_ptr<Result>& data)
                  { return data.get() == result->user_data; });
  }

private:
  struct Result
  {
    std::string name;
    std::string content;
    shaderc_include_result result;
  };

  //! The results are owned here, shaderc only holds user_data while it uses them
  std::vector<std::unique_ptr<Result>> m_results;
};

shaderc_shader_kind GetKind(vk::ShaderStageFlagBits stage)
{
  switch (stage)
  {
    case vk::ShaderStageFlagBits::eVertex:
      return shaderc_vertex_shader;
    case vk::ShaderStageFlagBits::eFragment:
      return shaderc_fragment_shader;
    default:
      return shaderc_glsl_infer_from_source;
  }
}
} // namespace

CVulkanShaderCompiler::CVulkanShaderCompiler(uint32_t apiVersion)
  : m_apiVersion(apiVersion),
    m_compiler(std::make_unique<shaderc::Compiler>())
{
}

CVulkanShaderCompiler::~CVulkanShaderCompiler() = default;

std::vector<uint32_t> CVulkanShaderCompiler::CompileSource(const std::string& source,
                                                           const std::string& name,
                                                           vk::ShaderStageFlagBits stage)
{
  shaderc::CompileOptions options;
  options.SetSourceLanguage(shaderc_source_language_glsl);
  options.SetTargetEnvironment(shaderc_target_env_vulkan, m_apiVersion >= VK_API_VERSION_1_1
                                                              ? shaderc_env_version_vulkan_1_1
                                                              : shaderc_env_version_vulkan_1_0);
  options.SetOptimizationLevel(shaderc_optimization_level_performance);

  const auto compiled = m_compiler->CompileGlslToSpv(source, GetKind(stage), name.c_str(), options);
  if (compiled.GetCompilationStatus() != shaderc_compilation_status_success)
  {
    CLog::LogF(LOGERROR, "cannot compile the shader {}: {}", name, compiled.GetErrorMessage());
    return {};
  }

  return {compiled.cbegin(), compiled.cend()};
}

std::string CVulkanShaderCompiler::PreprocessSource(const std::string& source,
                                                    const std::string& name,
                                                    vk::ShaderStageFlagBits stage)
{
  shaderc::CompileOptions options;
  options.SetSourceLanguage(shaderc_source_language_glsl);

  const auto preprocessed =
      m_compiler->PreprocessGlsl(source, GetKind(stage), name.c_str(), options);
  if (preprocessed.GetCompilationStatus() != shaderc_compilation_status_success)
  {
    CLog::LogF(LOGERROR, "cannot preprocess the shader {}: {}", name,
               preprocessed.GetErrorMessage());
    return {};
  }

  return {preprocessed.cbegin(), preprocessed.cend()};
}

std::vector<uint32_t> CVulkanShaderCompiler::Compile(const std::string& file,
                                                     vk::ShaderStageFlagBits stage,
                                                     const std::vector<std::string>& defines)
{
  const auto start = std::chrono::steady_clock::now();
  const auto elapsedMs = [&start]
  {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start)
        .count();
  };

  std::string source;
  if (!LoadFile(fmt::format("{}{}", SHADER_DIRECTORY, file), source))
  {
    CLog::LogF(LOGERROR, "cannot read the shader {}", file);
    return {};
  }

  const shaderc_env_version environment = m_apiVersion >= VK_API_VERSION_1_1
                                              ? shaderc_env_version_vulkan_1_1
                                              : shaderc_env_version_vulkan_1_0;

  const auto makeOptions = [&]
  {
    shaderc::CompileOptions options;
    options.SetSourceLanguage(shaderc_source_language_glsl);
    options.SetTargetEnvironment(shaderc_target_env_vulkan, environment);
    options.SetOptimizationLevel(shaderc_optimization_level_performance);
    options.SetIncluder(std::make_unique<CIncluder>());
    for (const std::string& define : defines)
      options.AddMacroDefinition(define);
    return options;
  };

  shaderc::Compiler& compiler = *m_compiler;
  const auto kind = GetKind(stage);

  // the preprocessed source has the includes and defines applied, so it is the cache key
  const auto preprocessed = compiler.PreprocessGlsl(source, kind, file.c_str(), makeOptions());
  if (preprocessed.GetCompilationStatus() != shaderc_compilation_status_success)
  {
    CLog::LogF(LOGERROR, "cannot preprocess the shader {}: {}", file,
               preprocessed.GetErrorMessage());
    return {};
  }

  // a new version of the compiler can generate other code for the same source
  unsigned int spvVersion{0};
  unsigned int spvRevision{0};
  shaderc_get_spv_version(&spvVersion, &spvRevision);

  const std::string key = KODI::UTILITY::CDigest::Calculate(
      KODI::UTILITY::CDigest::Type::SHA256,
      fmt::format(
          "{}{}{}{}.{}",
          std::string_view(preprocessed.cbegin(),
                           static_cast<size_t>(preprocessed.cend() - preprocessed.cbegin())),
          static_cast<int>(kind), static_cast<int>(environment), spvVersion, spvRevision));
  const std::string cachePath = fmt::format("{}{}.spv", CACHE_DIRECTORY, key);

  std::vector<uint8_t> cached;
  if (XFILE::CFile cacheFile; cacheFile.LoadFile(cachePath, cached) > 0 && cached.size() % 4 == 0)
  {
    std::vector<uint32_t> code(cached.size() / 4);
    std::copy_n(cached.begin(), cached.size(), reinterpret_cast<uint8_t*>(code.data()));
    CLog::LogF(LOGDEBUG, "{} from the cache in {} ms", file, elapsedMs());
    return code;
  }

  const auto compiled = compiler.CompileGlslToSpv(source, kind, file.c_str(), makeOptions());
  if (compiled.GetCompilationStatus() != shaderc_compilation_status_success)
  {
    CLog::LogF(LOGERROR, "cannot compile the shader {}: {}", file, compiled.GetErrorMessage());
    return {};
  }

  std::vector<uint32_t> code(compiled.cbegin(), compiled.cend());

  XFILE::CDirectory::Create(std::string(CACHE_DIRECTORY));
  if (XFILE::CFile cache; cache.OpenForWrite(cachePath, true))
    cache.Write(code.data(), code.size() * sizeof(uint32_t));

  CLog::LogF(LOGDEBUG, "{} compiled in {} ms", file, elapsedMs());
  return code;
}
