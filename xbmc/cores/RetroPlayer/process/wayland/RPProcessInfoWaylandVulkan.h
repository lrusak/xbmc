/*
 *  Copyright (C) 2026 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#pragma once

#include "cores/RetroPlayer/process/vulkan/RPProcessInfoVulkan.h"

namespace KODI
{
namespace RETRO
{
class CRPProcessInfoWaylandVulkan : public CRPProcessInfoVulkan
{
public:
  CRPProcessInfoWaylandVulkan();
  ~CRPProcessInfoWaylandVulkan() override = default;

  static std::unique_ptr<CRPProcessInfo> Create();
  static void Register();
};
} // namespace RETRO
} // namespace KODI
