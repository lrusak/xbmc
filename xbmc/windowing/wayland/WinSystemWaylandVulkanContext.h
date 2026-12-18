/*
 *  Copyright (C) 2017-2018 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#pragma once

#include "WinSystemWayland.h"
#include "rendering/vulkan/RenderSystemVulkan.h"

#include <thread>

namespace KODI
{
namespace WINDOWING
{
namespace WAYLAND
{

class CVaapiProxy;

class CWinSystemWaylandVulkanContext : public CWinSystemWayland,
                                       public KODI::RENDERING::VULKAN::CRenderSystemVulkan
{
public:
  static void Register();
  using CWinSystemWayland::Register;
  static std::unique_ptr<CWinSystemBase> CreateWinSystem();

  CWinSystemWaylandVulkanContext();
  ~CWinSystemWaylandVulkanContext() = default;

  // Implementation of CWinSystemBase via CWinSystemWayland
  CRenderSystemBase* GetRenderSystem() override { return this; }
  void* GetHWContext() override { return GetAddonContext(); }
  bool InitWindowSystem() override;
  bool DestroyWindowSystem() override;

  bool CreateNewWindow(const std::string& name, bool fullScreen, RESOLUTION_INFO& res) override;
  bool DestroyWindow() override;

  void PresentRender(bool rendered, bool videoLayer) override;

protected:
  void SetContextSize(CSizeInt size) override;

  bool CreateSurface() override;

private:
  struct delete_CVaapiProxy
  {
    void operator()(CVaapiProxy* p) const;
  };
  std::unique_ptr<CVaapiProxy, delete_CVaapiProxy> m_vaapiProxy;

  bool m_sizeChanged{false};

  std::thread m_selfTest;
};

} // namespace WAYLAND
} // namespace WINDOWING
} // namespace KODI
