/*
 *  Copyright (C) 2026 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#include "CaptureBlitVulkan.h"

#include "ServiceBroker.h"
#include "rendering/vulkan/RenderSystemVulkan.h"
#include "rendering/vulkan/VulkanDevice.h"

#include <algorithm>

namespace KODI
{
namespace RENDERING
{
namespace CAPTURE
{

std::unique_ptr<CCaptureBlit> CCaptureBlit::Create()
{
  return std::make_unique<CCaptureBlitVulkan>();
}

bool CCaptureBlitVulkan::Blit(const CRect& srcRect,
                              unsigned int width,
                              unsigned int height,
                              CaptureFormat format)
{
  // the region is read at its own size, the conversion of the consumer scales it
  m_staged = {};

  int x0{0};
  int y0{0};
  int x1{0};
  int y1{0};
  int fbHeight{0};
  if (!ClampToOutput(srcRect, x0, y0, x1, y1, fbHeight))
    return false;

  auto& device =
      static_cast<VULKAN::CRenderSystemVulkan*>(CServiceBroker::GetRenderSystem())->GetDevice();
  x1 = std::min(x1, static_cast<int>(device.GetExtent().width));
  y1 = std::min(y1, static_cast<int>(device.GetExtent().height));
  if (x1 <= x0 || y1 <= y0)
    return false;

  m_staged.width = static_cast<unsigned int>(x1 - x0);
  m_staged.height = static_cast<unsigned int>(y1 - y0);
  m_staged.stride = static_cast<int>(m_staged.width * 4);
  m_staged.format = AV_PIX_FMT_BGRA;
  m_staged.pixels = device.ReadFrame({{x0, y0}, {m_staged.width, m_staged.height}});
  return m_staged.pixels != nullptr;
}

bool CCaptureBlitVulkan::Read(CaptureResult& result)
{
  if (!m_staged.pixels)
    return false;

  FillResult(result, m_staged);
  return true;
}

} // namespace CAPTURE
} // namespace RENDERING
} // namespace KODI
