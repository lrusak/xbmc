/*
 *  Copyright (C) 2026 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#pragma once

#include "ShaderSlang.h"
#include "ShaderTextureVulkan.h"
#include "cores/RetroPlayer/shaders/IShader.h"
#include "rendering/vulkan/VulkanDevice.h"

#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include <vulkan/vulkan_raii.hpp>

namespace KODI::SHADER
{
class CShaderLutVulkan;

/*!
 * \brief A pass of a slang shader preset
 * \details The blocks and the samplers the pass declares are matched by name to the values of
 * the slang specification: MVP, the sizes of the source, the original, the output and the
 * other passes, the frame count and the parameters of the preset.
 */
class CShaderVulkan : public IShader
{
public:
  CShaderVulkan();
  ~CShaderVulkan() override;

  // Implementation of IShader
  bool Create(unsigned int passIdx,
              std::string passAlias,
              std::string shaderPath,
              std::string shaderSource,
              ShaderParameterMap shaderParameters,
              std::vector<std::shared_ptr<IShaderLut>> luts,
              unsigned int frameCountMod = 0) override;
  void Render(IShaderTexture& sourceTexture, IShaderTexture& targetTexture) override;
  void SetSizes(const float2& nextSize,
                const float2& prevSize = float2{},
                const float2& prevTextureSize = float2{}) override;
  bool PrepareParameters(IShaderTexture& sourceTexture,
                         const std::vector<std::unique_ptr<IShaderTexture>>& pShaderTextures,
                         const std::vector<std::unique_ptr<IShader>>& pShaders,
                         uint64_t frameCount) override;
  void UpdateMVP() override {}

  //! \brief How the pass reads its inputs
  void SetSampling(FilterType filter, WrapType wrap);

  const float2& GetInputSize() const { return m_inputSize; }
  const float2& GetOutputSize() const { return m_outputSize; }
  const std::string& GetAlias() const { return m_alias; }

private:
  //! \brief What a draw needs. A pass can be drawn more than once in a frame, and the GPU can
  //! still read the previous frames, so it is not shared.
  struct DrawResources
  {
    RENDERING::VULKAN::CVulkanUnique<vk::raii::Buffer> uniformBuffer;
    RENDERING::VULKAN::CVulkanUnique<vk::raii::DeviceMemory> uniformMemory;
    void* uniformMapped{nullptr};
    // the set is freed to the pool, so it is declared after it
    RENDERING::VULKAN::CVulkanUnique<vk::raii::DescriptorPool> pool;
    RENDERING::VULKAN::CVulkanUnique<vk::raii::DescriptorSet> set;
  };

  bool CreateLayouts();
  const vk::raii::Pipeline& GetPipeline(vk::Format format);
  DrawResources& NextDrawResources(uint32_t framebufferIndex);
  vk::Sampler GetSampler() const { return **m_sampler; }
  void FillBlock(const SLANG::Block& block, std::vector<uint8_t>& data) const;
  bool GetValue(const std::string& name, float* value, uint32_t& size) const;
  bool Resolve(const std::string& name, vk::ImageView& view, vk::Sampler& sampler, uint32_t fb);
  static void SetSize(float* value, const float2& size);

  RENDERING::VULKAN::CVulkanDevice* m_device;
  unsigned int m_passIdx{0};
  std::string m_alias;
  std::string m_path;
  ShaderParameterMap m_parameters;
  std::vector<std::shared_ptr<IShaderLut>> m_luts;
  unsigned int m_frameCountMod{0};

  SLANG::Reflection m_reflection;
  std::unique_ptr<vk::raii::ShaderModule> m_vertexModule;
  std::unique_ptr<vk::raii::ShaderModule> m_fragmentModule;
  RENDERING::VULKAN::CVulkanUnique<vk::raii::DescriptorSetLayout> m_setLayout;
  RENDERING::VULKAN::CVulkanUnique<vk::raii::PipelineLayout> m_pipelineLayout;
  std::map<vk::Format, RENDERING::VULKAN::CVulkanUnique<vk::raii::Pipeline>> m_pipelines;

  RENDERING::VULKAN::CVulkanUnique<vk::raii::Sampler> m_sampler;
  RENDERING::VULKAN::CVulkanUnique<vk::raii::Buffer> m_indexBuffer;
  RENDERING::VULKAN::CVulkanUnique<vk::raii::DeviceMemory> m_indexMemory;

  //! The draws of each framebuffer
  std::vector<std::vector<DrawResources>> m_frames;
  uint64_t m_drawFrame{0};
  size_t m_drawIndex{0};

  float2 m_inputSize;
  float2 m_outputSize;
  float2 m_originalSize;
  float2 m_finalSize;
  uint64_t m_frameCount{0};

  const IShaderImageVulkan* m_original{nullptr};
  std::vector<const IShaderImageVulkan*> m_passOutputs;
  std::vector<const CShaderVulkan*> m_passes;
  mutable std::set<std::string> m_warned;
};
} // namespace KODI::SHADER
