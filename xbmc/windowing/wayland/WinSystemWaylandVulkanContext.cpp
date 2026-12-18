/*
 *  Copyright (C) 2017-2018 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#include "WinSystemWaylandVulkanContext.h"

#include "OptionalsReg.h"
#include "cores/RetroPlayer/buffers/RenderBufferPoolVulkanSelfTest.h"
#include "cores/RetroPlayer/process/wayland/RPProcessInfoWaylandVulkan.h"
#include "cores/RetroPlayer/rendering/VideoRenderers/RPRendererGuiTexture.h"
#include "cores/VideoPlayer/VideoRenderers/RendererVulkan.h"
#include "utils/log.h"
#include "windowing/WindowSystemFactory.h"

#include <vulkan/vulkan_raii.hpp>

using namespace KODI::WINDOWING::WAYLAND;

void CWinSystemWaylandVulkanContext::Register()
{
  CWindowSystemFactory::RegisterWindowSystem(CreateWinSystem, "wayland");
}

std::unique_ptr<CWinSystemBase> CWinSystemWaylandVulkanContext::CreateWinSystem()
{
  return std::make_unique<CWinSystemWaylandVulkanContext>();
}

CWinSystemWaylandVulkanContext::CWinSystemWaylandVulkanContext()
  : KODI::RENDERING::VULKAN::CRenderSystemVulkan()
{
  m_instanceExtensions.emplace_back(VK_KHR_SURFACE_EXTENSION_NAME);
  m_instanceExtensions.emplace_back(VK_KHR_WAYLAND_SURFACE_EXTENSION_NAME);
}

bool CWinSystemWaylandVulkanContext::InitWindowSystem()
{
  if (!CWinSystemWayland::InitWindowSystem())
    return false;

  if (!CRenderSystemVulkan::InitRenderSystem())
    return false;

  CRendererVulkan::Register();
  RETRO::CRPProcessInfoWaylandVulkan::Register();
  RETRO::CRPProcessInfo::RegisterRendererFactory(new RETRO::CRendererFactoryGuiTexture);

  return true;
}

bool CWinSystemWaylandVulkanContext::DestroyWindowSystem()
{
  return CWinSystemWayland::DestroyWindowSystem();
}

bool CWinSystemWaylandVulkanContext::CreateNewWindow(const std::string& name,
                                                     bool fullScreen,
                                                     RESOLUTION_INFO& res)
{
  if (!CWinSystemWayland::CreateNewWindow(name, fullScreen, res))
    return false;

  // a surface only takes one color management object and the Vulkan WSI needs it
  ReleaseColorManagementSurface();

  if (!CreateSurface())
    return false;

  if (!ResetRenderSystem(res.iWidth, res.iHeight))
    return false;

  // the renderer imports the surfaces with the device
  bool general;
  bool deepColor;
  m_vaapiProxy.reset(WAYLAND::VaapiProxyCreate());
  WAYLAND::VaapiProxyConfig(m_vaapiProxy.get(), GetConnection()->GetDisplay(), nullptr);
  WAYLAND::VAAPIRegisterRenderVulkan(
      m_vaapiProxy.get(), GetDevice().GetCapabilities().GetRenderNode(), general, deepColor);
  if (general)
    WAYLAND::VAAPIRegister(m_vaapiProxy.get(), deepColor);

  if (std::getenv("KODI_VULKAN_CORE_SELFTEST"))
    m_selfTest = std::thread(&RETRO::RunVulkanCoreSelfTest);

  return true;
}

bool CWinSystemWaylandVulkanContext::DestroyWindow()
{
  if (m_selfTest.joinable())
    m_selfTest.join();

  DestroyRenderSystem();

  return CWinSystemWayland::DestroyWindow();
}

void CWinSystemWaylandVulkanContext::PresentRender(bool rendered, bool videoLayer)
{
  PrepareFramePresentation();

  // frames drawn without the GUI (the video layer) have to be presented as well
  if (!Present())
  {
    // For presentation feedback: Get notification of the next vblank even
    // when contents did not change
    GetMainSurface().commit();
    // Make sure it reaches the compositor
    GetConnection()->GetDisplay().flush();
  }

  FinishFramePresentation();

  if (m_sizeChanged)
  {
    CLog::LogF(LOGDEBUG, "Resetting render system to {}x{}", m_width, m_height);
    CRenderSystemVulkan::ResetRenderSystem(m_width, m_height);
    m_sizeChanged = false;
  }
}

void CWinSystemWaylandVulkanContext::SetContextSize(CSizeInt size)
{

  // Propagate changed dimensions to render system if necessary
  if (m_width != size.Width() || m_height != size.Height())
  {
    m_width = size.Width();
    m_height = size.Height();
    m_sizeChanged = true;
  }
}

bool CWinSystemWaylandVulkanContext::CreateSurface()
{
  vk::WaylandSurfaceCreateInfoKHR surfaceCreateInfo({}, this->GetConnection()->GetDisplay(),
                                                    this->GetMainSurface());

  m_nativeSurface = std::make_unique<vk::raii::SurfaceKHR>(*m_instance, surfaceCreateInfo);
  if (!m_nativeSurface)
    return false;

  return true;
}

void CWinSystemWaylandVulkanContext::delete_CVaapiProxy::operator()(CVaapiProxy* p) const
{
  WAYLAND::VaapiProxyDelete(p);
}
