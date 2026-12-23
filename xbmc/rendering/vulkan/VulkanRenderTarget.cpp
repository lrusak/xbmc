/*
 *  Copyright (C) 2005-2018 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#include "VulkanRenderTarget.h"

#include <array>

using namespace KODI::RENDERING::VULKAN;

CVulkanRenderTarget::CVulkanRenderTarget(const vk::raii::Device& device,
                                         vk::Format format,
                                         const vk::Extent2D& extent,
                                         const std::vector<vk::ImageView>& imageViews,
                                         vk::Format stencilFormat,
                                         const std::vector<vk::ImageView>& stencilViews,
                                         vk::ImageLayout finalLayout)
  : m_format(format),
    m_extent(extent),
    m_hasStencil(stencilFormat != vk::Format::eUndefined)
{
  vk::AttachmentDescription attachmentDescription;
  attachmentDescription.setFormat(format)
      .setSamples(vk::SampleCountFlagBits::e1)
      .setLoadOp(vk::AttachmentLoadOp::eClear)
      .setStoreOp(vk::AttachmentStoreOp::eStore)
      .setFinalLayout(finalLayout);

  vk::AttachmentDescription stencilDescription;
  stencilDescription.setFormat(stencilFormat)
      .setSamples(vk::SampleCountFlagBits::e1)
      .setLoadOp(vk::AttachmentLoadOp::eDontCare)
      .setStoreOp(vk::AttachmentStoreOp::eDontCare)
      .setStencilLoadOp(vk::AttachmentLoadOp::eClear)
      .setStencilStoreOp(vk::AttachmentStoreOp::eDontCare)
      .setFinalLayout(vk::ImageLayout::eDepthStencilAttachmentOptimal);

  vk::AttachmentReference attachmentReference;
  attachmentReference.setAttachment(0).setLayout(vk::ImageLayout::eColorAttachmentOptimal);

  vk::AttachmentReference stencilReference;
  stencilReference.setAttachment(1).setLayout(vk::ImageLayout::eDepthStencilAttachmentOptimal);

  vk::SubpassDescription subpassDescription;
  subpassDescription.setPipelineBindPoint(vk::PipelineBindPoint::eGraphics)
      .setColorAttachments(attachmentReference);
  if (m_hasStencil)
    subpassDescription.setPDepthStencilAttachment(&stencilReference);

  vk::SubpassDependency subpassDependency;
  subpassDependency.setSrcSubpass(VK_SUBPASS_EXTERNAL)
      .setDstSubpass(0)
      .setSrcStageMask(vk::PipelineStageFlagBits::eColorAttachmentOutput |
                       vk::PipelineStageFlagBits::eEarlyFragmentTests |
                       vk::PipelineStageFlagBits::eLateFragmentTests)
      .setDstStageMask(vk::PipelineStageFlagBits::eColorAttachmentOutput |
                       vk::PipelineStageFlagBits::eEarlyFragmentTests |
                       vk::PipelineStageFlagBits::eLateFragmentTests)
      .setSrcAccessMask({})
      .setDstAccessMask(vk::AccessFlagBits::eColorAttachmentRead |
                        vk::AccessFlagBits::eColorAttachmentWrite |
                        vk::AccessFlagBits::eDepthStencilAttachmentRead |
                        vk::AccessFlagBits::eDepthStencilAttachmentWrite);

  // what is drawn can be sampled or copied by later work
  vk::SubpassDependency outputDependency;
  outputDependency.setSrcSubpass(0)
      .setDstSubpass(VK_SUBPASS_EXTERNAL)
      .setSrcStageMask(vk::PipelineStageFlagBits::eColorAttachmentOutput)
      .setDstStageMask(vk::PipelineStageFlagBits::eFragmentShader |
                       vk::PipelineStageFlagBits::eTransfer)
      .setSrcAccessMask(vk::AccessFlagBits::eColorAttachmentWrite)
      .setDstAccessMask(vk::AccessFlagBits::eShaderRead | vk::AccessFlagBits::eTransferRead);

  const std::array<vk::SubpassDependency, 2> dependencies{subpassDependency, outputDependency};

  std::vector<vk::AttachmentDescription> attachmentDescriptions{attachmentDescription};
  if (m_hasStencil)
    attachmentDescriptions.emplace_back(stencilDescription);

  vk::RenderPassCreateInfo renderPassCreateInfo;
  renderPassCreateInfo.setAttachments(attachmentDescriptions)
      .setSubpasses(subpassDescription)
      .setDependencies(dependencies);

  m_renderPass = device.createRenderPass(renderPassCreateInfo);

  attachmentDescriptions.front()
      .setLoadOp(vk::AttachmentLoadOp::eLoad)
      .setInitialLayout(finalLayout);
  m_loadRenderPass = device.createRenderPass(renderPassCreateInfo);

  for (size_t i = 0; i < imageViews.size(); i++)
  {
    std::vector<vk::ImageView> attachments{imageViews[i]};
    if (m_hasStencil)
      attachments.emplace_back(stencilViews[i]);

    vk::FramebufferCreateInfo framebufferCreateInfo;
    framebufferCreateInfo.setRenderPass(*m_renderPass)
        .setAttachments(attachments)
        .setWidth(extent.width)
        .setHeight(extent.height)
        .setLayers(1);

    m_framebuffers.emplace_back(device.createFramebuffer(framebufferCreateInfo));
  }
}
