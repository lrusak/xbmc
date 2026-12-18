/*
 *  Copyright (C) 2026 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#pragma once

#include "cores/RetroPlayer/shaders/vulkan/ShaderTextureVulkan.h"
#include "cores/VideoSettings.h"
#include "rendering/vulkan/VertexBuffer.h"
#include "rendering/vulkan/VulkanDevice.h"

#include <memory>
#include <vector>

#include <glm/glm.hpp>
#include <vulkan/vulkan_raii.hpp>

namespace KODI::RENDERING::VULKAN
{
class CVulkanShader;
}

/*!
 * \brief The scaling of a picture with a convolution, in two passes like OpenGL
 *
 * The renderer draws the picture as RGB to an image of the size of the source between
 * BeginSourcePass() and EndSourcePass(). The convolution shader then scales that image to the
 * screen.
 */
class CVideoScalerVulkan
{
public:
  CVideoScalerVulkan();
  ~CVideoScalerVulkan();

  static bool Supports(ESCALINGMETHOD method);

  /*!
   * \brief Make the image and the weights for a method and a size of the source
   * \return false if they can't be made, the picture is drawn without the scaler then
   */
  bool Configure(ESCALINGMETHOD method, unsigned int width, unsigned int height);
  bool IsConfigured(ESCALINGMETHOD method, unsigned int width, unsigned int height) const;
  void Reset();

  //! \brief The vertices that cover the image of the source with the part of a texture that has the
  //! picture
  static std::vector<KODI::RENDERING::VULKAN::Vertex> GetSourceVertices(float uMax = 1.0f,
                                                                        float vMax = 1.0f);

  void BeginSourcePass();
  void EndSourcePass();

  KODI::RENDERING::VULKAN::CVulkanShader& GetShader() const;

  //! \brief The set of the image the source pass drew in this frame
  vk::DescriptorSet GetDescriptorSet();

  //! \brief The number of levels that the draws to the screen dither to, 0 for no dither
  static float GetDitherLevels();

  //! \brief The fragment constants of the shader, the size of a texel of the source
  glm::mat4 GetConstants() const;

private:
  //! The set is freed to the pool, so it is declared after it
  struct Descriptors
  {
    KODI::RENDERING::VULKAN::CVulkanUnique<vk::raii::DescriptorPool> pool;
    KODI::RENDERING::VULKAN::CVulkanUnique<vk::raii::DescriptorSet> set;
  };

  bool CreateWeights(ESCALINGMETHOD method);

  ESCALINGMETHOD m_method{VS_SCALINGMETHOD_LINEAR};
  unsigned int m_width{0};
  unsigned int m_height{0};

  std::unique_ptr<KODI::SHADER::CShaderTextureVulkan> m_source;
  KODI::RENDERING::VULKAN::CVulkanUnique<vk::raii::Image> m_weightsImage;
  KODI::RENDERING::VULKAN::CVulkanUnique<vk::raii::DeviceMemory> m_weightsMemory;
  KODI::RENDERING::VULKAN::CVulkanUnique<vk::raii::ImageView> m_weightsView;
  std::vector<Descriptors> m_descriptors;
};
