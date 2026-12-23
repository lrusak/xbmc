/*
 *  Copyright (C) 2005-2018 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#pragma once

#include <vector>

#include <vulkan/vulkan_raii.hpp>

namespace KODI
{
namespace RENDERING
{
namespace VULKAN
{

//! \brief The colour and stencil attachments that a frame is drawn to, with the render pass and
//! framebuffers for them
//! \details Pipelines built for one target can be used with any target of the same format.
class CVulkanRenderTarget
{
public:
  //! \param stencilFormat eUndefined for a target without a stencil attachment
  //! \param stencilViews a view of a stencil image for each of the image views, which is cleared
  //! when the pass begins
  //! \param finalLayout the layout the images are left in when the pass ends
  CVulkanRenderTarget(const vk::raii::Device& device,
                      vk::Format format,
                      const vk::Extent2D& extent,
                      const std::vector<vk::ImageView>& imageViews,
                      vk::Format stencilFormat,
                      const std::vector<vk::ImageView>& stencilViews,
                      vk::ImageLayout finalLayout);

  const vk::raii::RenderPass& GetRenderPass() const { return m_renderPass; }
  //! \brief A compatible render pass that draws on top of what the first one left in the image
  const vk::raii::RenderPass& GetLoadRenderPass() const { return m_loadRenderPass; }
  const vk::raii::Framebuffer& GetFramebuffer(size_t index) const { return m_framebuffers[index]; }
  vk::Format GetFormat() const { return m_format; }
  bool HasStencil() const { return m_hasStencil; }
  const vk::Extent2D& GetExtent() const { return m_extent; }

private:
  vk::Format m_format;
  vk::Extent2D m_extent;
  bool m_hasStencil;
  vk::raii::RenderPass m_renderPass{nullptr};
  vk::raii::RenderPass m_loadRenderPass{nullptr};
  std::vector<vk::raii::Framebuffer> m_framebuffers;
};

} // namespace VULKAN
} // namespace RENDERING
} // namespace KODI
