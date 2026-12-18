/*
 *  Copyright (C) 2026 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#pragma once

#include "BaseRenderBuffer.h"
#include "video/RenderBufferGuiTexture.h"

#include <memory>
#include <mutex>

#include <vulkan/vulkan_raii.hpp>

namespace KODI
{
namespace RETRO
{
//! \brief The command buffer of a copy and the fence that tells when it is done
struct VulkanCaptureSync
{
  ~VulkanCaptureSync();
  //! \brief Block until the copy is done
  void Wait() const;

  // A command pool is for one thread at a time, the copies are recorded on the client's thread
  // and their command buffers freed on whichever thread drops them
  std::shared_ptr<std::mutex> poolLock;
  // The pool is released last, after the command buffer
  std::shared_ptr<vk::raii::CommandPool> pool;
  std::unique_ptr<vk::raii::CommandBuffer> commandBuffer;
  std::unique_ptr<vk::raii::Fence> fence;
  // What the draw of the copy uses
  std::unique_ptr<vk::raii::DescriptorPool> descriptorPool;
  std::unique_ptr<vk::raii::DescriptorSets> descriptorSets;
  std::unique_ptr<vk::raii::Framebuffer> framebuffer;
};

//! \brief What the stream is given for the client. A Vulkan client has no framebuffer to draw to.
class CRenderBufferVulkanClient : public CBaseRenderBuffer
{
public:
  bool Allocate(AVPixelFormat format, unsigned int width, unsigned int height) override
  {
    m_width = width;
    m_height = height;
    return true;
  }
  size_t GetFrameSize() const override { return 0; }
  uint8_t* GetMemory() override { return nullptr; }
  bool UploadTexture() override { return true; }
  //! The stream treats 0 as no framebuffer, so this is the token for "the client's image"
  uintptr_t GetCurrentFramebuffer() override { return 1; }
};

//! \brief A copy of a frame the client rendered, that is sampled by the GUI texture renderer
class CRenderBufferVulkanCapture : public CRenderBufferGuiTexture
{
public:
  CRenderBufferVulkanCapture();
  ~CRenderBufferVulkanCapture() override;

  // Implementation of IRenderBuffer via CRenderBufferGuiTexture
  bool Allocate(AVPixelFormat format, unsigned int width, unsigned int height) override;
  //! Waits for the copy, which was submitted on the client's queue
  bool UploadTexture() override;

  void SetSync(std::shared_ptr<VulkanCaptureSync> sync) { m_sync = std::move(sync); }

private:
  std::shared_ptr<VulkanCaptureSync> m_sync;
};
} // namespace RETRO
} // namespace KODI
