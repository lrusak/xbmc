/*
 *  Copyright (C) 2026 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#include "VideoScalerVulkan.h"

#include "ServiceBroker.h"
#include "VideoShaders/ConvolutionKernels.h"
#include "rendering/vulkan/RenderSystemVulkan.h"
#include "rendering/vulkan/VulkanResources.h"
#include "rendering/vulkan/VulkanShader.h"
#include "utils/log.h"
#include "windowing/WinSystem.h"

#include <array>
#include <bit>
#include <cstdint>

using namespace KODI::RENDERING::VULKAN;

namespace
{
constexpr int WEIGHTS = 256;

CRenderSystemVulkan& GetRenderSystem()
{
  return *static_cast<CRenderSystemVulkan*>(CServiceBroker::GetRenderSystem());
}

//! \brief The half precision float of a weight, which is small and has no use for denormals
uint16_t ToHalf(float value)
{
  const uint32_t bits = std::bit_cast<uint32_t>(value);
  const uint16_t sign = (bits >> 16) & 0x8000;
  const int exponent = static_cast<int>((bits >> 23) & 0xFF) - 127 + 15;
  if (exponent <= 0)
    return sign;
  if (exponent >= 31)
    return sign | 0x7BFF;
  return sign | (exponent << 10) | ((bits & 0x7FFFFF) >> 13);
}

vk::Format GetSourceFormat(CVulkanDevice& device)
{
  const auto features =
      vk::FormatFeatureFlagBits::eColorAttachment | vk::FormatFeatureFlagBits::eSampledImage;
  const auto properties =
      device.GetPhysicalDevice().getFormatProperties(vk::Format::eR16G16B16A16Sfloat);
  return (properties.optimalTilingFeatures & features) == features ? vk::Format::eR16G16B16A16Sfloat
                                                                   : vk::Format::eR8G8B8A8Unorm;
}
} // namespace

CVideoScalerVulkan::CVideoScalerVulkan() = default;
CVideoScalerVulkan::~CVideoScalerVulkan() = default;

bool CVideoScalerVulkan::Supports(ESCALINGMETHOD method)
{
  switch (method)
  {
    case VS_SCALINGMETHOD_CUBIC_B_SPLINE:
    case VS_SCALINGMETHOD_CUBIC_MITCHELL:
    case VS_SCALINGMETHOD_CUBIC_CATMULL:
    case VS_SCALINGMETHOD_CUBIC_0_075:
    case VS_SCALINGMETHOD_CUBIC_0_1:
    case VS_SCALINGMETHOD_LANCZOS2:
    case VS_SCALINGMETHOD_LANCZOS3_FAST:
    case VS_SCALINGMETHOD_SPLINE36_FAST:
    case VS_SCALINGMETHOD_LANCZOS3:
    case VS_SCALINGMETHOD_SPLINE36:
      return true;
    default:
      return false;
  }
}

bool CVideoScalerVulkan::IsConfigured(ESCALINGMETHOD method,
                                      unsigned int width,
                                      unsigned int height) const
{
  return m_source && m_method == method && m_width == width && m_height == height;
}

void CVideoScalerVulkan::Reset()
{
  m_descriptors.clear();
  m_weightsView.reset();
  m_weightsImage.reset();
  m_weightsMemory.reset();
  m_source.reset();
}

bool CVideoScalerVulkan::Configure(ESCALINGMETHOD method, unsigned int width, unsigned int height)
{
  Reset();
  m_method = method;
  m_width = width;
  m_height = height;

  auto& renderSystem = GetRenderSystem();
  auto& device = renderSystem.GetDevice();

  m_source =
      std::make_unique<KODI::SHADER::CShaderTextureVulkan>(width, height, GetSourceFormat(device));
  if (!m_source->Create() || !CreateWeights(method))
  {
    Reset();
    return false;
  }

  auto& shader = GetShader();
  const size_t images = device.GetSwapchainImagesSize();
  m_descriptors.resize(images);
  for (size_t i = 0; i < images; i++)
  {
    m_descriptors[i].pool = shader.CreateUniqueDescriptorPool();
    m_descriptors[i].set = shader.CreateUniqueDescriptorSet(*m_descriptors[i].pool);
    shader.UpdateDescriptorWrites(*m_descriptors[i].set,
                                  m_source->GetView(static_cast<uint32_t>(i)), **m_weightsView);
  }

  return true;
}

bool CVideoScalerVulkan::CreateWeights(ESCALINGMETHOD method)
{
  CConvolutionKernel kernel(method, WEIGHTS);

  std::array<uint16_t, WEIGHTS * 4> weights;
  for (size_t i = 0; i < weights.size(); i++)
    weights[i] = ToHalf(kernel.GetFloatPixels()[i]);

  auto& resources = GetRenderSystem().GetDevice().GetResources();
  const vk::Extent3D extent(WEIGHTS, 1, 1);
  try
  {
    std::tie(m_weightsImage, m_weightsMemory) = resources.CreateImage(
        vk::Extent2D(WEIGHTS, 1), vk::Format::eR16G16B16A16Sfloat, vk::ImageTiling::eOptimal,
        vk::ImageUsageFlagBits::eTransferDst | vk::ImageUsageFlagBits::eSampled,
        vk::MemoryPropertyFlagBits::eDeviceLocal);
    m_weightsView = resources.CreateImageView(*m_weightsImage, vk::Format::eR16G16B16A16Sfloat);
    resources.CopyRegion(*m_weightsImage, extent, extent, vk::Offset3D(0, 0, 0),
                         vk::Format::eR16G16B16A16Sfloat,
                         reinterpret_cast<unsigned char*>(weights.data()), WEIGHTS);
  }
  catch (const vk::SystemError& err)
  {
    CLog::LogF(LOGERROR, "cannot create the weights of the scaler: {}", err.what());
    return false;
  }

  return true;
}

std::vector<Vertex> CVideoScalerVulkan::GetSourceVertices(float uMax, float vMax)
{
  // the pass has no projection, y points down in the clip space of Vulkan
  constexpr float x[4] = {-1.0f, 1.0f, 1.0f, -1.0f};
  constexpr float y[4] = {-1.0f, -1.0f, 1.0f, 1.0f};
  const float u[4] = {0.0f, uMax, uMax, 0.0f};
  const float v[4] = {0.0f, 0.0f, vMax, vMax};

  std::vector<Vertex> vertices(4);
  for (int i = 0; i < 4; i++)
  {
    vertices[i].pos = glm::vec3(x[i], y[i], 0.0f);
    vertices[i].color = glm::vec4(1.0f);
    vertices[i].texCoord0 = glm::vec2(u[i], v[i]);
    vertices[i].texCoord1 = glm::vec2(0.0f);
  }
  return vertices;
}

void CVideoScalerVulkan::BeginSourcePass()
{
  auto& device = GetRenderSystem().GetDevice();
  device.BeginOffscreenPass(m_source->GetTarget(), device.GetImageIndex());
  device.SetProjection(glm::mat4(1.0f));
}

void CVideoScalerVulkan::EndSourcePass()
{
  GetRenderSystem().GetDevice().EndOffscreenPass();
}

CVulkanShader& CVideoScalerVulkan::GetShader() const
{
  const bool sixTaps =
      m_method == VS_SCALINGMETHOD_LANCZOS3 || m_method == VS_SCALINGMETHOD_SPLINE36;
  return GetRenderSystem().GetShader(sixTaps ? VULKANSHADER::VIDEO_CONVOLUTION_6X6
                                             : VULKANSHADER::VIDEO_CONVOLUTION_4X4);
}

vk::DescriptorSet CVideoScalerVulkan::GetDescriptorSet()
{
  const uint32_t index = GetRenderSystem().GetDevice().GetImageIndex();
  return **m_descriptors[index % m_descriptors.size()].set;
}

float CVideoScalerVulkan::GetDitherLevels()
{
  const auto [enabled, depth] = CServiceBroker::GetWinSystem()->GetDitherSettings();
  if (!enabled)
    return 0.0f;

  // the swapchain has 8 bits, which a depth of 0 takes as it is
  return static_cast<float>((1 << (depth == 0 ? 8 : depth)) - 1);
}

glm::mat4 CVideoScalerVulkan::GetConstants() const
{
  glm::mat4 constants(0.0f);
  constants[0][0] = 1.0f / static_cast<float>(m_width);
  constants[0][1] = 1.0f / static_cast<float>(m_height);
  constants[0][2] = GetDitherLevels();
  return constants;
}
