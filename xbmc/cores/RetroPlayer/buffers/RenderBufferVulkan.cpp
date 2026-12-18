/*
 *  Copyright (C) 2026 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#include "RenderBufferVulkan.h"

#include "ServiceBroker.h"
#include "guilib/TextureVulkan.h"
#include "rendering/vulkan/RenderSystemVulkan.h"
#include "utils/log.h"

using namespace KODI;
using namespace RETRO;

VulkanCaptureSync::~VulkanCaptureSync()
{
  Wait();

  if (poolLock)
  {
    std::lock_guard lock(*poolLock);
    commandBuffer.reset();
  }
}

void VulkanCaptureSync::Wait() const
{
  if (!fence)
    return;

  auto& renderSystem =
      static_cast<RENDERING::VULKAN::CRenderSystemVulkan&>(*CServiceBroker::GetRenderSystem());
  try
  {
    std::ignore = renderSystem.GetDevice().GetDevice().waitForFences(**fence, VK_TRUE, UINT64_MAX);
  }
  catch (const vk::SystemError& err)
  {
    CLog::LogF(LOGERROR, "Waiting for the frame copy failed: {}", err.what());
  }
}

CRenderBufferVulkanCapture::CRenderBufferVulkanCapture()
  : CRenderBufferGuiTexture(SCALINGMETHOD::NEAREST)
{
}

CRenderBufferVulkanCapture::~CRenderBufferVulkanCapture()
{
  // The pool keeps the sync alive for a while, but the copy has to be done before the image goes
  if (m_sync)
    m_sync->Wait();
}

bool CRenderBufferVulkanCapture::Allocate(AVPixelFormat format,
                                          unsigned int width,
                                          unsigned int height)
{
  m_textureFormat = XB_FMT_RGBA8;
  m_texture = CTexture::CreateTexture(width, height, m_textureFormat);
  if (!static_cast<CTextureVulkan&>(*m_texture).CreateRenderTarget())
    return false;

  m_format = AV_PIX_FMT_NONE;
  m_width = m_texture->GetTextureWidth();
  m_height = m_texture->GetTextureHeight();
  return true;
}

bool CRenderBufferVulkanCapture::UploadTexture()
{
  if (m_sync)
    m_sync->Wait();
  return true;
}
