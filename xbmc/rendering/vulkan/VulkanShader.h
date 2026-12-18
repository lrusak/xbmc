/*
 *  Copyright (C) 2005-2018 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#pragma once

#include "VulkanDevice.h"
#include "VulkanShaders.h"
#include "windowing/GraphicContext.h"

#include <map>
#include <memory>
#include <tuple>

#include <vulkan/vulkan_raii.hpp>

namespace KODI
{
namespace RENDERING
{
namespace VULKAN
{

class CVulkanShader
{
public:
  //! \param immutableSampler the sampler of the shader, if the set layout has to be made with one
  explicit CVulkanShader(CVulkanDevice& device,
                         VULKANSHADER method,
                         vk::Sampler immutableSampler = {});
  CVulkanShader() = delete;
  ~CVulkanShader() = default;

  bool InitializeShader();

  CVulkanUnique<vk::raii::DescriptorPool> CreateUniqueDescriptorPool();

  CVulkanUnique<vk::raii::DescriptorSet> CreateUniqueDescriptorSet(
      const vk::raii::DescriptorPool& descriptorPool);

  void UpdateDescriptorWrites(const vk::raii::DescriptorSet& descriptorSet,
                              vk::ImageView imageView,
                              vk::ImageView diffuseImageView,
                              vk::ImageView thirdImageView = {},
                              bool nearest = false);

  //! \brief Record a draw of indexed triangles into a secondary command buffer for this frame
  //! \details The draw is clipped to the stencil layer of the graphics context. With a
  //! \p stencilWrite layer it sets that layer instead of drawing colour.
  void RecordDraw(vk::raii::CommandBuffer& commandBuffer,
                  vk::DescriptorSet descriptorSet,
                  vk::Buffer vertexBuffer,
                  vk::DeviceSize vertexOffset,
                  vk::Buffer indexBuffer,
                  uint32_t indexCount,
                  const glm::mat4* fragmentMatrix = nullptr,
                  STENCIL_LAYER stencilWrite = STENCIL_LAYER::NONE);

  void SetAlpha(bool alpha) { m_alpha = alpha; }

private:
  void CreateUniqueDescriptorLayout();
  void CreateUniquePipelineLayout();
  void CreateUniqueVertexShaderModule();
  void CreateUniqueFragmentShaderModule();
  const vk::raii::Pipeline& GetPipeline(const CVulkanRenderTarget& target, bool stencilWrite);
  void CreateUniqueTextureSampler();

  CVulkanDevice& m_device;
  VULKANSHADER m_method;

  vk::Sampler m_immutableSampler;

  bool m_alpha = false;

  std::unique_ptr<vk::raii::DescriptorSetLayout> m_descriptorSetLayout;

  std::unique_ptr<vk::raii::PipelineLayout> m_pipelineLayout;

  std::unique_ptr<vk::raii::ShaderModule> m_vertShaderModule;
  std::unique_ptr<vk::raii::ShaderModule> m_fragShaderModule;

  // one pipeline per blend mode and target format, created when first drawn
  std::map<std::tuple<bool, vk::Format, bool, bool>, vk::raii::Pipeline> m_pipelines;

  std::unique_ptr<vk::raii::Sampler> m_sampler;
  std::unique_ptr<vk::raii::Sampler> m_nearestSampler;

  // the matrix of ordered dither of the shaders that draw video
  CVulkanUnique<vk::raii::Image> m_ditherImage;
  CVulkanUnique<vk::raii::DeviceMemory> m_ditherMemory;
  CVulkanUnique<vk::raii::ImageView> m_ditherView;

  void CreateDitherImage();
};

} // namespace VULKAN
} // namespace RENDERING
} // namespace KODI
