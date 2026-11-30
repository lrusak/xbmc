/*
 *  Copyright (C) 2026 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#include "AdapterAddresses.h"

#include "utils/log.h"

#include "platform/win32/CharsetConverter.h"

#include <algorithm>
#include <cstdint>

// clang-format off
#include <winsock2.h>
#include <ws2ipdef.h>
#include <iphlpapi.h>
// clang-format on

std::vector<KODI::NETWORK::InterfaceInfo> KODI::PLATFORM::WINDOWS::GetAdapterInterfaces()
{
  const ULONG flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_INCLUDE_PREFIX |
                      GAA_FLAG_INCLUDE_GATEWAYS;
  ULONG size = 0;
  std::vector<uint8_t> buffer;
  ULONG result = ERROR_BUFFER_OVERFLOW;
  // The list can grow between the two calls.
  for (int attempt = 0; attempt < 3 && result == ERROR_BUFFER_OVERFLOW; ++attempt)
  {
    buffer.resize(size);
    result = GetAdaptersAddresses(AF_UNSPEC, flags, nullptr,
                                  reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buffer.data()), &size);
  }

  // The interfaces that reach the internet, IPv4 first.
  const auto getRouteInterface = [](const char* address)
  {
    sockaddr_storage storage;
    NETWORK::CIpAddress::Parse(address)->ToSockaddr(storage);
    DWORD index = 0;
    return GetBestInterfaceEx(reinterpret_cast<sockaddr*>(&storage), &index) == NO_ERROR ? index
                                                                                         : 0;
  };
  const DWORD internetIndex4 = getRouteInterface("8.8.8.8");
  const DWORD internetIndex6 = getRouteInterface("2001:4860:4860::8888");

  std::vector<NETWORK::InterfaceInfo> interfaces;
  if (result != NO_ERROR)
  {
    CLog::LogF(LOGDEBUG, "GetAdaptersAddresses() failed with error {}", result);
    return interfaces;
  }

  for (auto* adapter = reinterpret_cast<const IP_ADAPTER_ADDRESSES*>(buffer.data()); adapter;
       adapter = adapter->Next)
  {
    if (adapter->IfType == IF_TYPE_SOFTWARE_LOOPBACK)
      continue;

    NETWORK::InterfaceInfo& iface = interfaces.emplace_back();
    // AdapterName is a GUID; the friendly name is what users see, such as "Ethernet 2".
    iface.name = KODI::PLATFORM::WINDOWS::FromW(adapter->FriendlyName);
    iface.index = adapter->Ipv6IfIndex != 0 ? adapter->Ipv6IfIndex : adapter->IfIndex;
    iface.running = adapter->OperStatus == IfOperStatusUp;
    iface.internetRoute =
        (internetIndex4 != 0 && adapter->IfIndex == internetIndex4) ||
        (internetIndex4 == 0 && internetIndex6 != 0 && adapter->Ipv6IfIndex == internetIndex6);

    NETWORK::MacAddress mac;
    if (adapter->PhysicalAddressLength == mac.size())
    {
      std::copy_n(adapter->PhysicalAddress, mac.size(), mac.begin());
      iface.mac = mac;
    }

    for (auto* unicast = adapter->FirstUnicastAddress; unicast; unicast = unicast->Next)
    {
      if (const auto address = NETWORK::CIpAddress::FromSockaddr(unicast->Address.lpSockaddr))
        iface.addresses.push_back({*address, unicast->OnLinkPrefixLength});
    }

    for (auto* gateway = adapter->FirstGatewayAddress; gateway; gateway = gateway->Next)
    {
      if (const auto address = NETWORK::CIpAddress::FromSockaddr(gateway->Address.lpSockaddr))
        iface.gateways.push_back(*address);
    }

    for (auto* server = adapter->FirstDnsServerAddress; server; server = server->Next)
    {
      if (const auto address = NETWORK::CIpAddress::FromSockaddr(server->Address.lpSockaddr))
        iface.nameServers.push_back(address->ToString());
    }
  }

  return interfaces;
}
