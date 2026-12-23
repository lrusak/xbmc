/*
 *  Copyright (C) 2026 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#include "ScreenshotSurfaceVulkan.h"

#include "ServiceBroker.h"
#include "rendering/vulkan/RenderSystemVulkan.h"
#include "rendering/vulkan/VulkanDevice.h"
#include "utils/Screenshot.h"

using namespace KODI::RENDERING::VULKAN;

void CScreenshotSurfaceVulkan::Register()
{
  CScreenShot::Register(CScreenshotSurfaceVulkan::CreateSurface);
}

std::unique_ptr<IScreenshotSurface> CScreenshotSurfaceVulkan::CreateSurface()
{
  return std::make_unique<CScreenshotSurfaceVulkan>();
}

bool CScreenshotSurfaceVulkan::Read(const ScreenshotContext& ctx)
{
  auto& device = static_cast<CRenderSystemVulkan*>(CServiceBroker::GetRenderSystem())->GetDevice();
  const vk::Extent2D extent = device.GetExtent();

  auto pixels = device.ReadFrame({{0, 0}, extent});
  if (!pixels)
    return false;

  m_width = static_cast<int>(extent.width);
  m_height = static_cast<int>(extent.height);
  m_stride = m_width * 4;
  m_format = AV_PIX_FMT_BGRA;
  m_buffer = pixels.release();
  return true;
}
