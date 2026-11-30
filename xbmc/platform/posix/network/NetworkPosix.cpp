/*
 *  Copyright (C) 2005-2018 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#include "NetworkPosix.h"

#include "utils/log.h"

#include <fstream>
#include <sstream>
#include <string_view>
#include <utility>

using namespace KODI;

std::vector<std::string> CNetworkPosix::ReadNameServers(const char* path)
{
  std::vector<std::string> nameServers;
  std::ifstream file(path);
  std::string line;
  while (std::getline(file, line))
  {
    std::istringstream words(line);
    std::string keyword;
    std::string address;
    if (!(words >> keyword >> address) || keyword != "nameserver")
      continue;

    // A link-local server may carry a zone, such as fe80::1%eth0.
    const std::string_view withoutZone = std::string_view(address).substr(0, address.find('%'));
    if (const auto ip = NETWORK::CIpAddress::Parse(withoutZone))
      nameServers.push_back(ip->ToString() + address.substr(withoutZone.size()));
  }
  return nameServers;
}

CNetworkPosix::CNetworkPosix(std::unique_ptr<PLATFORM::POSIX::CKernelNetwork> kernel)
  : m_kernel(std::move(kernel))
{
  // Query after subscribing, so that a change in between isn't missed.
  if (!m_kernel->StartWatching([this] { QueryInterfaces(); }))
    CLog::LogF(LOGWARNING, "Requerying the interfaces on every lookup instead");
  QueryInterfaces();
}

CNetworkPosix::~CNetworkPosix()
{
  m_kernel->StopWatching();
}

void CNetworkPosix::QueryInterfaces()
{
  std::unique_lock lock(m_queryMutex);
  if (auto interfaces = m_kernel->QueryInterfaces())
    GetInterfaces().SetInterfaces(std::move(*interfaces));
}

std::vector<std::string> CNetworkPosix::GetNameServers()
{
  // res_ninit() only reports IPv4 servers.
  return ReadNameServers("/etc/resolv.conf");
}

std::optional<NETWORK::MacAddress> CNetworkPosix::LookupHostMacAddress(
    const NETWORK::CIpAddress& host)
{
  return m_kernel->LookupNeighbour(host);
}

// Without a watcher, requery on every lookup, as the interfaces are a snapshot.
void CNetworkPosix::UpdateInterfaces()
{
  if (!m_kernel->IsWatching())
    QueryInterfaces();
}
