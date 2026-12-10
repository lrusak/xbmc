/*
 *  Copyright (C) 2026 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#include "ShaderTextureVulkan.h"

#include "ServiceBroker.h"
#include "rendering/vulkan/RenderSystemVulkan.h"
#include "rendering/vulkan/VulkanResources.h"
#include "rendering/vulkan/VulkanShader.h"
#include "utils/log.h"

using namespace KODI;
using namespace KODI::SHADER;
using namespace KODI::RENDERING::VULKAN;

CVulkanUnique<vk::raii::Sampler> KODI::SHADER::CreateShaderSampler(FilterType filter, WrapType wrap)
{
  const vk::Filter vkFilter =
      filter == FilterType::LINEAR ? vk::Filter::eLinear : vk::Filter::eNearest;

  vk::SamplerAddressMode mode = vk::SamplerAddressMode::eClampToBorder;
  switch (wrap)
  {
    case WrapType::EDGE:
      mode = vk::SamplerAddressMode::eClampToEdge;
      break;
    case WrapType::REPEAT:
      mode = vk::SamplerAddressMode::eRepeat;
      break;
    case WrapType::MIRRORED_REPEAT:
      mode = vk::SamplerAddressMode::eMirroredRepeat;
      break;
    case WrapType::BORDER:
      break;
  }

  vk::SamplerCreateInfo info;
  info.setMagFilter(vkFilter)
      .setMinFilter(vkFilter)
      .setMipmapMode(vk::SamplerMipmapMode::eNearest)
      .setAddressModeU(mode)
      .setAddressModeV(mode)
      .setAddressModeW(mode)
      .setBorderColor(vk::BorderColor::eFloatTransparentBlack);

  auto& device = static_cast<CRenderSystemVulkan*>(CServiceBroker::GetRenderSystem())->GetDevice();
  return device.MakeUnique<vk::raii::Sampler>(device.GetDevice(), info);
}

CShaderTextureVulkan::CShaderTextureVulkan(unsigned int width,
                                           unsigned int height,
                                           vk::Format format)
  : m_device(&static_cast<CRenderSystemVulkan*>(CServiceBroker::GetRenderSystem())->GetDevice()),
    m_width(width),
    m_height(height),
    m_format(format)
{
}

CShaderTextureVulkan::~CShaderTextureVulkan()
{
  // the passes of the frames in flight can still draw to the images and the framebuffers
  if (m_target)
    m_device->WaitIdle();
}

bool CShaderTextureVulkan::Create()
{
  const vk::Extent2D extent(m_width, m_height);
  auto& resources = m_device->GetResources();

  std::vector<vk::ImageView> views;
  try
  {
    for (size_t i = 0; i < m_device->GetSwapchainImagesSize(); i++)
    {
      Image& image = m_images.emplace_back();
      std::tie(image.image, image.memory) = resources.CreateImage(
          extent, m_format, vk::ImageTiling::eOptimal,
          vk::ImageUsageFlagBits::eColorAttachment | vk::ImageUsageFlagBits::eSampled,
          vk::MemoryPropertyFlagBits::eDeviceLocal);
      image.view = resources.CreateImageView(*image.image, m_format);
      views.emplace_back(**image.view);
    }

    m_target = std::make_unique<CVulkanRenderTarget>(
        m_device->GetDevice(), m_format, extent, views, vk::Format::eUndefined,
        std::vector<vk::ImageView>{}, vk::ImageLayout::eShaderReadOnlyOptimal);
  }
  catch (const vk::SystemError& err)
  {
    CLog::LogF(LOGERROR, "cannot create the {}x{} image: {}", m_width, m_height, err.what());
    return false;
  }

  return true;
}

vk::DescriptorSet CShaderTextureVulkan::GetDescriptorSet(uint32_t framebufferIndex)
{
  if (m_descriptors.empty())
  {
    auto& shader = static_cast<CRenderSystemVulkan*>(CServiceBroker::GetRenderSystem())
                       ->GetShader(VULKANSHADER::TEXTURE);
    m_descriptors.resize(m_images.size());
    for (size_t i = 0; i < m_images.size(); i++)
    {
      m_descriptors[i].pool = shader.CreateUniqueDescriptorPool();
      m_descriptors[i].set = shader.CreateUniqueDescriptorSet(*m_descriptors[i].pool);
      const vk::ImageView view = **m_images[i].view;
      shader.UpdateDescriptorWrites(*m_descriptors[i].set, view, view);
    }
  }

  return **m_descriptors[framebufferIndex % m_descriptors.size()].set;
}

vk::ImageView CShaderTextureVulkan::GetView(uint32_t framebufferIndex) const
{
  return **m_images[framebufferIndex % m_images.size()].view;
}
