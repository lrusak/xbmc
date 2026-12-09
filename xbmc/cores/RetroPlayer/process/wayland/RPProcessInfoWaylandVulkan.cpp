/*
 *  Copyright (C) 2026 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#include "RPProcessInfoWaylandVulkan.h"

using namespace KODI;
using namespace RETRO;

CRPProcessInfoWaylandVulkan::CRPProcessInfoWaylandVulkan() : CRPProcessInfoVulkan("Wayland")
{
}

std::unique_ptr<CRPProcessInfo> CRPProcessInfoWaylandVulkan::Create()
{
  return std::make_unique<CRPProcessInfoWaylandVulkan>();
}

void CRPProcessInfoWaylandVulkan::Register()
{
  CRPProcessInfo::RegisterProcessControl(CRPProcessInfoWaylandVulkan::Create);
}
