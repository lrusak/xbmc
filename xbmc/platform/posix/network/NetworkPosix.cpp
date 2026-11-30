/*
 *  Copyright (C) 2005-2018 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#include "NetworkPosix.h"

#include <utility>

using namespace KODI;

CNetworkPosix::CNetworkPosix(std::unique_ptr<PLATFORM::POSIX::CKernelNetwork> kernel)
  : m_kernel(std::move(kernel))
{
  QueryInterfaces();
}

void CNetworkPosix::QueryInterfaces()
{
  std::optional<std::vector<NETWORK::InterfaceInfo>> interfaces = m_kernel->QueryInterfaces();
  if (!interfaces)
    return;

  // Interfaces without a MAC address, such as loopback and tunnels, have never been listed.
  std::erase_if(*interfaces, [](const auto& iface) { return !iface.mac; });

  GetInterfaces().SetInterfaces(std::move(*interfaces));
}

std::optional<NETWORK::MacAddress> CNetworkPosix::LookupHostMacAddress(
    const NETWORK::CIpAddress& host)
{
  return m_kernel->LookupNeighbour(host);
}

// The interfaces are a snapshot, so requery them on every lookup.
void CNetworkPosix::UpdateInterfaces()
{
  QueryInterfaces();
}
