/*
 *  Copyright (C) 2023 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#include "ServiceBroker.h"
#include "network/Network.h"
#include "network/NetworkUtils.h"

#include <initializer_list>
#include <memory>
#include <string>
#include <tuple>
#include <vector>

#include <arpa/inet.h>
#include <gtest/gtest.h>
#include <netinet/in.h>
#include <sys/socket.h>

using namespace KODI;

class TestNetwork : public testing::Test
{
public:
  TestNetwork() = default;
  ~TestNetwork() = default;

  bool PingHost(const std::string& ip) const
  {
    static auto& network = CServiceBroker::GetNetwork();

    return network.PingHost(inet_addr(ip.c_str()), GetPort(), GetTimeout());
  }

  unsigned int GetPort() const { return m_port; }
  unsigned int GetTimeout() const { return m_timeoutMs; }

private:
  unsigned int m_port{0};
  unsigned int m_timeoutMs{100};
};

TEST_F(TestNetwork, PingHost)
{
  EXPECT_TRUE(PingHost("127.0.0.1"));
  EXPECT_FALSE(PingHost("10.254.254.254"));
}

namespace
{
NETWORK::InterfaceInfo MakeInterface(bool connected,
                                     const std::string& ip,
                                     const std::string& gateway,
                                     uint8_t prefixLength = 24)
{
  NETWORK::InterfaceInfo iface;
  iface.name = "if-" + ip;
  iface.running = connected;
  iface.mac = NETWORK::MacAddress{0x02, 0, 0, 0, 0, static_cast<uint8_t>(ip.size())};
  iface.addresses.push_back({*NETWORK::CIpAddress::Parse(ip), prefixLength});
  if (!gateway.empty())
    iface.gateways.push_back(*NETWORK::CIpAddress::Parse(gateway));
  return iface;
}

CNetworkInterfaces::InterfaceList MakeInterfaces(
    std::initializer_list<std::tuple<bool, std::string, std::string>> specs)
{
  CNetworkInterfaces::InterfaceList list;
  for (const auto& [connected, ip, gateway] : specs)
    list.push_back(MakeInterface(connected, ip, gateway));
  return list;
}
} // namespace

TEST(TestNetworkInterfaces, PrefersConnectedInterfaceWithGateway)
{
  CNetworkInterfaces interfaces;
  interfaces.SetInterfaces(MakeInterfaces({{false, "192.0.2.1", "192.0.2.254"},
                                           {true, "198.51.100.1", ""},
                                           {true, "203.0.113.1", "203.0.113.254"}}));

  EXPECT_TRUE(interfaces.IsConnected());
  EXPECT_EQ(interfaces.GetCurrentIPAddress(), "203.0.113.1");
  EXPECT_EQ(interfaces.GetDefaultGateway(), "203.0.113.254");
  EXPECT_EQ(interfaces.GetMacAddress(), "02:00:00:00:00:0B");
}

TEST(TestNetworkInterfaces, FallsBackToConnectedInterfaceWithoutGateway)
{
  CNetworkInterfaces interfaces;
  interfaces.SetInterfaces(
      MakeInterfaces({{false, "192.0.2.1", "192.0.2.254"}, {true, "198.51.100.1", ""}}));

  EXPECT_TRUE(interfaces.IsConnected());
  EXPECT_EQ(interfaces.GetCurrentIPAddress(), "198.51.100.1");
}

TEST(TestNetworkInterfaces, NothingConnected)
{
  CNetworkInterfaces interfaces;
  EXPECT_FALSE(interfaces.IsAvailable());

  interfaces.SetInterfaces(MakeInterfaces({{false, "192.0.2.1", "192.0.2.254"}}));

  EXPECT_TRUE(interfaces.IsAvailable());
  EXPECT_FALSE(interfaces.IsConnected());
  EXPECT_EQ(interfaces.GetCurrentIPAddress(), "");
  EXPECT_EQ(interfaces.GetMacAddress(), "");
}

TEST(TestNetworkInterfaces, MatchesSubnetOfAnyConnectedInterface)
{
  CNetworkInterfaces interfaces;
  interfaces.SetInterfaces(MakeInterfaces({{true, "192.0.2.1", "192.0.2.254"},
                                           {true, "198.51.100.1", ""},
                                           {false, "203.0.113.1", ""}}));

  EXPECT_TRUE(interfaces.HasInterfaceForIP(*NETWORK::CIpAddress::Parse("192.0.2.77")));
  EXPECT_TRUE(interfaces.HasInterfaceForIP(*NETWORK::CIpAddress::Parse("198.51.100.77")));
  EXPECT_FALSE(interfaces.HasInterfaceForIP(*NETWORK::CIpAddress::Parse("203.0.113.77")));
  EXPECT_TRUE(interfaces.HasIPAddress("203.0.113.1"));
  EXPECT_FALSE(interfaces.HasIPAddress("203.0.113.2"));

  interfaces.SetInterfaces({MakeInterface(true, "2001:db8:1::5", "", 64)});
  EXPECT_TRUE(interfaces.HasInterfaceForIP(*NETWORK::CIpAddress::Parse("2001:db8:1::77")));
  EXPECT_FALSE(interfaces.HasInterfaceForIP(*NETWORK::CIpAddress::Parse("2001:db8:2::77")));
  EXPECT_FALSE(interfaces.HasInterfaceForIP(*NETWORK::CIpAddress::Parse("192.0.2.77")));
}

TEST(TestNetworkInterfaces, DefaultInterfaceWins)
{
  CNetworkInterfaces interfaces;
  interfaces.SetInterfaces(MakeInterfaces({{true, "192.0.2.1", "192.0.2.254"}}));
  interfaces.SetDefaultInterface(MakeInterface(true, "198.51.100.1", ""));

  EXPECT_EQ(interfaces.GetCurrentIPAddress(), "198.51.100.1");

  interfaces.SetDefaultInterface(std::nullopt);

  EXPECT_EQ(interfaces.GetCurrentIPAddress(), "192.0.2.1");
}

TEST(TestNetworkInterfaces, PrefersIPv4ThenGlobalIPv6)
{
  NETWORK::InterfaceInfo iface = MakeInterface(true, "fe80::1", "fe80::ff", 64);
  CNetworkInterfaces interfaces;
  interfaces.SetInterfaces({iface});
  EXPECT_FALSE(interfaces.IsConnected());

  iface.addresses.push_back({*NETWORK::CIpAddress::Parse("2001:db8::1"), 64});
  interfaces.SetInterfaces({iface});
  EXPECT_TRUE(interfaces.IsConnected());
  EXPECT_EQ(interfaces.GetCurrentIPAddress(), "2001:db8::1");
  EXPECT_EQ(interfaces.GetNetmask(), "");
  EXPECT_EQ(interfaces.GetDefaultGateway(), "fe80::ff");

  iface.addresses.push_back({*NETWORK::CIpAddress::Parse("192.0.2.1"), 24});
  iface.gateways.push_back(*NETWORK::CIpAddress::Parse("192.0.2.254"));
  interfaces.SetInterfaces({iface});
  EXPECT_EQ(interfaces.GetCurrentIPAddress(), "192.0.2.1");
  EXPECT_EQ(interfaces.GetNetmask(), "255.255.255.0");
  EXPECT_EQ(interfaces.GetDefaultGateway(), "192.0.2.254");
  EXPECT_TRUE(interfaces.HasIPAddress("2001:db8::1"));
  EXPECT_TRUE(interfaces.HasIPAddress("2001:DB8:0::1"));
}

TEST(TestNetworkInterfaces, PrefersGlobalIPv6OverLinkLocalIPv4)
{
  NETWORK::InterfaceInfo iface = MakeInterface(true, "169.254.1.1", "");
  CNetworkInterfaces interfaces;
  interfaces.SetInterfaces({iface});
  EXPECT_EQ(interfaces.GetCurrentIPAddress(), "169.254.1.1");

  iface.addresses.push_back({*NETWORK::CIpAddress::Parse("2001:db8::1"), 64});
  interfaces.SetInterfaces({iface});
  EXPECT_EQ(interfaces.GetCurrentIPAddress(), "2001:db8::1");
}

TEST(TestNetworkInterfaces, NameServersOfOtherInterfacesForTunnel)
{
  NETWORK::InterfaceInfo tunnel = MakeInterface(true, "10.8.0.2", "");
  tunnel.internetRoute = true;
  NETWORK::InterfaceInfo ethernet = MakeInterface(true, "192.0.2.1", "192.0.2.254");
  ethernet.nameServers = {"192.0.2.53"};
  CNetworkInterfaces interfaces;
  interfaces.SetInterfaces({tunnel, ethernet});
  EXPECT_EQ(interfaces.GetNameServers(), std::vector<std::string>{"192.0.2.53"});

  tunnel.nameServers = {"10.8.0.1"};
  interfaces.SetInterfaces({tunnel, ethernet});
  EXPECT_EQ(interfaces.GetNameServers(), std::vector<std::string>{"10.8.0.1"});
}

TEST(TestNetworkInterfaces, PrefersInternetRoute)
{
  NETWORK::InterfaceInfo tunnel = MakeInterface(true, "10.8.0.2", "");
  tunnel.mac.reset();

  // A split tunnel doesn't take over.
  CNetworkInterfaces interfaces;
  interfaces.SetInterfaces({tunnel, MakeInterface(true, "192.0.2.1", "192.0.2.254")});
  EXPECT_EQ(interfaces.GetCurrentIPAddress(), "192.0.2.1");

  // A full tunnel does, even without a gateway.
  tunnel.internetRoute = true;
  interfaces.SetInterfaces({MakeInterface(true, "192.0.2.1", "192.0.2.254"), tunnel});
  EXPECT_EQ(interfaces.GetCurrentIPAddress(), "10.8.0.2");
  // The tunnel has no MAC address of its own.
  EXPECT_EQ(interfaces.GetMacAddress(), "02:00:00:00:00:09");
}

TEST(TestIpAddress, ParseAndFormat)
{
  EXPECT_EQ(NETWORK::CIpAddress::Parse("192.0.2.1")->ToString(), "192.0.2.1");
  EXPECT_EQ(NETWORK::CIpAddress::Parse("2001:DB8:0:0::1")->ToString(), "2001:db8::1");
  EXPECT_FALSE(NETWORK::CIpAddress::Parse("example.com"));
  EXPECT_FALSE(NETWORK::CIpAddress::Parse(""));

  const auto ipv4 = NETWORK::CIpAddress::FromIPv4(inet_addr("192.0.2.1"));
  EXPECT_EQ(ipv4.ToString(), "192.0.2.1");
  EXPECT_EQ(ipv4.ToIPv4(), inet_addr("192.0.2.1"));
  EXPECT_EQ(ipv4, *NETWORK::CIpAddress::Parse("192.0.2.1"));

  for (const char* text : {"192.0.2.1", "2001:db8::1"})
  {
    sockaddr_storage storage;
    NETWORK::CIpAddress::Parse(text)->ToSockaddr(storage);
    EXPECT_EQ(NETWORK::CIpAddress::FromSockaddr(reinterpret_cast<const sockaddr*>(&storage)),
              NETWORK::CIpAddress::Parse(text));
  }
}

TEST(TestIpAddress, Classify)
{
  EXPECT_TRUE(NETWORK::CIpAddress::Parse("127.0.0.1")->IsLoopback());
  EXPECT_TRUE(NETWORK::CIpAddress::Parse("::1")->IsLoopback());
  EXPECT_TRUE(NETWORK::CIpAddress::Parse("169.254.1.1")->IsLinkLocal());
  EXPECT_TRUE(NETWORK::CIpAddress::Parse("fe80::1")->IsLinkLocal());
  EXPECT_TRUE(NETWORK::CIpAddress::Parse("febf::1")->IsLinkLocal());
  EXPECT_FALSE(NETWORK::CIpAddress::Parse("fec0::1")->IsLinkLocal());
  EXPECT_TRUE(NETWORK::CIpAddress::Parse("0.0.0.0")->IsAny());
  EXPECT_TRUE(NETWORK::CIpAddress::Parse("::")->IsAny());
}

TEST(TestIpAddress, InSubnet)
{
  const auto network4 = *NETWORK::CIpAddress::Parse("192.0.2.0");
  EXPECT_TRUE(NETWORK::CIpAddress::Parse("192.0.2.77")->InSubnet(network4, 24));
  EXPECT_TRUE(NETWORK::CIpAddress::Parse("192.0.3.77")->InSubnet(network4, 23));
  EXPECT_FALSE(NETWORK::CIpAddress::Parse("192.0.3.77")->InSubnet(network4, 24));
  EXPECT_TRUE(NETWORK::CIpAddress::Parse("203.0.113.1")->InSubnet(network4, 0));
  EXPECT_FALSE(NETWORK::CIpAddress::Parse("192.0.2.1")->InSubnet(network4, 33));

  const auto network6 = *NETWORK::CIpAddress::Parse("2001:db8:1::");
  EXPECT_TRUE(NETWORK::CIpAddress::Parse("2001:db8:1::5")->InSubnet(network6, 64));
  EXPECT_FALSE(NETWORK::CIpAddress::Parse("2001:db8:2::5")->InSubnet(network6, 64));
  EXPECT_FALSE(NETWORK::CIpAddress::Parse("192.0.2.1")->InSubnet(network6, 0));
}

TEST(TestNetworkUtils, GetIpStr)
{
  sockaddr_in ipv4{};
  ipv4.sin_family = AF_INET;
  ASSERT_EQ(inet_pton(AF_INET, "192.0.2.1", &ipv4.sin_addr), 1);
  EXPECT_EQ(NETWORK::GetIpStr(reinterpret_cast<const sockaddr*>(&ipv4)), "192.0.2.1");

  sockaddr_in6 ipv6{};
  ipv6.sin6_family = AF_INET6;
  ASSERT_EQ(inet_pton(AF_INET6, "2001:db8::1", &ipv6.sin6_addr), 1);
  EXPECT_EQ(NETWORK::GetIpStr(reinterpret_cast<const sockaddr*>(&ipv6)), "2001:db8::1");

  sockaddr unknown{};
  unknown.sa_family = AF_UNSPEC;
  EXPECT_EQ(NETWORK::GetIpStr(&unknown), "");
  EXPECT_EQ(NETWORK::GetIpStr(nullptr), "");
}

TEST(TestNetworkUtils, GetMaskByPrefixLength)
{
  EXPECT_EQ(NETWORK::GetMaskByPrefixLength(0), "0.0.0.0");
  EXPECT_EQ(NETWORK::GetMaskByPrefixLength(1), "128.0.0.0");
  EXPECT_EQ(NETWORK::GetMaskByPrefixLength(8), "255.0.0.0");
  EXPECT_EQ(NETWORK::GetMaskByPrefixLength(23), "255.255.254.0");
  EXPECT_EQ(NETWORK::GetMaskByPrefixLength(24), "255.255.255.0");
  EXPECT_EQ(NETWORK::GetMaskByPrefixLength(32), "255.255.255.255");
  EXPECT_EQ(NETWORK::GetMaskByPrefixLength(33), "");
}

namespace
{
class CLocalNetwork : public CNetworkBase
{
public:
  CLocalNetwork()
  {
    GetInterfaces().SetInterfaces(MakeInterfaces({{true, "192.0.2.1", "192.0.2.254"}}));
  }

  bool GetHostName(std::string& hostname) override
  {
    hostname = "kodi-box";
    return true;
  }
  bool PingHost(unsigned long, unsigned int) override { return false; }
  std::vector<std::string> GetNameServers() override { return {}; }

  void SetInterfaces(CNetworkInterfaces::InterfaceList interfaces)
  {
    GetInterfaces().SetInterfaces(std::move(interfaces));
  }
};
} // namespace

TEST(TestNetworkBase, AvailableOnlyWhenConnected)
{
  CLocalNetwork network;
  EXPECT_TRUE(network.IsAvailable());

  network.SetInterfaces(MakeInterfaces({{false, "192.0.2.1", "192.0.2.254"}}));
  EXPECT_FALSE(network.IsAvailable());
  EXPECT_FALSE(network.IsConnected());
}

TEST(TestNetworkBase, IsLocalHost)
{
  CLocalNetwork network;
  EXPECT_FALSE(network.IsLocalHost(""));
  EXPECT_TRUE(network.IsLocalHost("127.0.0.1"));
  EXPECT_TRUE(network.IsLocalHost("127.1.2.3"));
  EXPECT_TRUE(network.IsLocalHost("::1"));
  EXPECT_TRUE(network.IsLocalHost("[::1]"));
  EXPECT_TRUE(network.IsLocalHost("LocalHost"));
  EXPECT_TRUE(network.IsLocalHost("Kodi-Box"));
  EXPECT_TRUE(network.IsLocalHost("192.0.2.1"));
  EXPECT_FALSE(network.IsLocalHost("192.0.2.2"));
  EXPECT_FALSE(network.IsLocalHost("[]"));
  EXPECT_FALSE(network.IsLocalHost("example.com"));
}
