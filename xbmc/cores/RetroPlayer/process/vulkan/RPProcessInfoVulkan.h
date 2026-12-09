/*
 *  Copyright (C) 2026 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */
#pragma once

#include "cores/RetroPlayer/process/RPProcessInfo.h"

namespace KODI
{
namespace RETRO
{
//! \brief Base of the process info of the platforms that render with Vulkan
class CRPProcessInfoVulkan : public CRPProcessInfo
{
public:
  CRPProcessInfoVulkan(std::string platformName);
  ~CRPProcessInfoVulkan() override = default;
};
} // namespace RETRO
} // namespace KODI
