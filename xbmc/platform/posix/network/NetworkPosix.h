/*
 *  Copyright (C) 2005-2018 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#pragma once

#include "network/Network.h"

#include "platform/posix/network/KernelNetwork.h"

#include <memory>
#include <mutex>
#include <string>
#include <vector>

class CNetworkPosix : public CNetworkBase
{
public:
  ~CNetworkPosix() override;

  std::vector<std::string> GetNameServers() override;

protected:
  //! Queries the interfaces, then requeries them whenever the kernel reports a change, or on
  //! every lookup if it can't be watched.
  explicit CNetworkPosix(std::unique_ptr<KODI::PLATFORM::POSIX::CKernelNetwork> kernel);

  void UpdateInterfaces() override;
  std::optional<KODI::NETWORK::MacAddress> LookupHostMacAddress(
      const KODI::NETWORK::CIpAddress& host) override;

  //! The name servers of a resolv.conf file.
  static std::vector<std::string> ReadNameServers(const char* path);

private:
  void QueryInterfaces();

  std::unique_ptr<KODI::PLATFORM::POSIX::CKernelNetwork> m_kernel;

  //! Keeps an older query from being published over a newer one.
  std::mutex m_queryMutex;
};
