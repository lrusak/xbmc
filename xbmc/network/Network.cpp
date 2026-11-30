/*
 *  Copyright (C) 2005-2018 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#include "Network.h"

#include "ServiceBroker.h"
#include "SocketOptions.h"
#include "messaging/ApplicationMessenger.h"
#include "network/NetworkServices.h"
#include "network/NetworkUtils.h"
#include "settings/Settings.h"
#include "settings/SettingsComponent.h"
#include "utils/log.h"

#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#ifdef TARGET_WINDOWS
#include "platform/win32/WIN32Util.h"
#include "utils/CharsetConverter.h"
#endif
#include "utils/StringUtils.h"
#include "utils/XTimeUtils.h"

#include <algorithm>

/* slightly modified in_ether taken from the etherboot project (http://sourceforge.net/projects/etherboot) */
bool in_ether (const char *bufp, unsigned char *addr)
{
  if (strlen(bufp) != 17)
    return false;

  char c;
  const char *orig;
  unsigned char *ptr = addr;
  unsigned val;

  int i = 0;
  orig = bufp;

  while ((*bufp != '\0') && (i < 6))
  {
    val = 0;
    c = *bufp++;

    if (isdigit(c))
      val = c - '0';
    else if (c >= 'a' && c <= 'f')
      val = c - 'a' + 10;
    else if (c >= 'A' && c <= 'F')
      val = c - 'A' + 10;
    else
      return false;

    val <<= 4;
    c = *bufp;
    if (isdigit(c))
      val |= c - '0';
    else if (c >= 'a' && c <= 'f')
      val |= c - 'a' + 10;
    else if (c >= 'A' && c <= 'F')
      val |= c - 'A' + 10;
    else if (c == ':' || c == '-' || c == 0)
      val >>= 4;
    else
      return false;

    if (c != 0)
      bufp++;

    *ptr++ = (unsigned char) (val & 0377);
    i++;

    if (*bufp == ':' || *bufp == '-')
      bufp++;
  }

  if (bufp - orig != 17)
    return false;

  return true;
}

CNetworkBase::CNetworkBase() :
  m_services(new CNetworkServices())
{
  // Handled on the application thread, so that the threads requerying the interfaces don't wait
  // for the services.
  m_interfaces.SetChangeCallback(
      []
      { CServiceBroker::GetAppMessenger()->PostMsg(TMSG_NETWORKMESSAGE, INTERFACES_CHANGED, 0); });
  CServiceBroker::GetAppMessenger()->PostMsg(TMSG_NETWORKMESSAGE, SERVICES_UP, 0);
}

CNetworkBase::~CNetworkBase()
{
  CServiceBroker::GetAppMessenger()->PostMsg(TMSG_NETWORKMESSAGE, SERVICES_DOWN, 0);
}

using namespace KODI;

namespace
{
std::string FormatMacAddress(const NETWORK::MacAddress& mac)
{
  return StringUtils::Format("{:02X}:{:02X}:{:02X}:{:02X}:{:02X}:{:02X}", mac[0], mac[1], mac[2],
                             mac[3], mac[4], mac[5]);
}
} // namespace

bool NETWORK::InterfaceInfo::IsConnected() const
{
  return running && !loopback && GetPrimaryAddress() != nullptr;
}

const NETWORK::InterfaceAddress* NETWORK::InterfaceInfo::GetPrimaryAddress() const
{
  const auto find = [this](bool ipv4, bool linkLocal) -> const InterfaceAddress*
  {
    const auto entry = std::ranges::find_if(addresses,
                                            [ipv4, linkLocal](const auto& candidate)
                                            {
                                              return candidate.address.IsIPv4() == ipv4 &&
                                                     candidate.address.IsLinkLocal() == linkLocal;
                                            });
    return entry != addresses.end() ? &*entry : nullptr;
  };

  if (const InterfaceAddress* address = find(true, false))
    return address;
  if (const InterfaceAddress* address = find(false, false))
    return address;
  // A self-assigned IPv4 address still reaches the local link.
  return find(true, true);
}

std::optional<NETWORK::CIpAddress> NETWORK::InterfaceInfo::GetAddress(
    CIpAddress::Family family) const
{
  const auto entry = std::ranges::find_if(addresses,
                                          [family](const auto& candidate)
                                          {
                                            return candidate.address.GetFamily() == family &&
                                                   (candidate.address.IsIPv4() ||
                                                    !candidate.address.IsLinkLocal());
                                          });
  return entry != addresses.end() ? std::optional(entry->address) : std::nullopt;
}

void CNetworkInterfaces::SetInterfaces(InterfaceList interfaces)
{
  auto list = std::make_shared<const InterfaceList>(std::move(interfaces));
  std::function<void()> onChange;
  {
    std::unique_lock lock(m_mutex);
    if (*m_state.interfaces != *list)
      onChange = m_onChange;
    m_state.interfaces.swap(list);
  }
  if (onChange)
    onChange();
}

void CNetworkInterfaces::SetDefaultInterface(std::optional<NETWORK::InterfaceInfo> info)
{
  std::shared_ptr<const NETWORK::InterfaceInfo> defaultInterface;
  if (info)
    defaultInterface = std::make_shared<const NETWORK::InterfaceInfo>(std::move(*info));

  std::function<void()> onChange;
  {
    std::unique_lock lock(m_mutex);
    const bool changed =
        static_cast<bool>(defaultInterface) != static_cast<bool>(m_state.defaultInterface) ||
        (defaultInterface && *defaultInterface != *m_state.defaultInterface);
    if (changed)
      onChange = m_onChange;
    m_state.defaultInterface.swap(defaultInterface);
  }
  if (onChange)
    onChange();
}

void CNetworkInterfaces::SetChangeCallback(std::function<void()> callback)
{
  std::unique_lock lock(m_mutex);
  m_onChange = std::move(callback);
}

std::shared_ptr<const CNetworkInterfaces::InterfaceList> CNetworkInterfaces::GetAll() const
{
  std::unique_lock lock(m_mutex);
  return m_state.interfaces;
}

CNetworkInterfaces::State CNetworkInterfaces::GetState() const
{
  std::unique_lock lock(m_mutex);
  return m_state;
}

const NETWORK::InterfaceInfo* CNetworkInterfaces::GetFirstConnectedInterface(const State& state)
{
  if (state.defaultInterface)
    return state.defaultInterface.get();

  const NETWORK::InterfaceInfo* withGateway = nullptr;
  const NETWORK::InterfaceInfo* fallbackInterface = nullptr;
  for (const auto& iface : *state.interfaces)
  {
    if (!iface.IsConnected())
      continue;

    if (iface.internetRoute)
      return &iface;
    if (!withGateway && !iface.gateways.empty())
      withGateway = &iface;
    if (!fallbackInterface)
      fallbackInterface = &iface;
  }

  return withGateway ? withGateway : fallbackInterface;
}

std::optional<NETWORK::InterfaceInfo> CNetworkInterfaces::GetCurrent() const
{
  const State state = GetState();
  const NETWORK::InterfaceInfo* iface = GetFirstConnectedInterface(state);
  if (!iface)
    return {};
  return *iface;
}

bool CNetworkInterfaces::IsAvailable() const
{
  std::unique_lock lock(m_mutex);
  return !m_state.interfaces->empty();
}

bool CNetworkInterfaces::IsConnected() const
{
  return GetFirstConnectedInterface(GetState()) != nullptr;
}

std::string CNetworkInterfaces::GetCurrentIPAddress() const
{
  const State state = GetState();
  const NETWORK::InterfaceInfo* iface = GetFirstConnectedInterface(state);
  const NETWORK::InterfaceAddress* address = iface ? iface->GetPrimaryAddress() : nullptr;
  return address ? address->address.ToString() : std::string{};
}

std::optional<NETWORK::MacAddress> CNetworkInterfaces::GetMac(const State& state)
{
  const NETWORK::InterfaceInfo* iface = GetFirstConnectedInterface(state);
  if (!iface)
    return {};
  if (iface->mac)
    return iface->mac;

  // A tunnel has no MAC address, so use that of a connected interface that has one.
  const auto withMac = std::ranges::find_if(*state.interfaces, [](const auto& candidate)
                                            { return candidate.IsConnected() && candidate.mac; });
  return withMac != state.interfaces->end() ? withMac->mac : std::nullopt;
}

std::string CNetworkInterfaces::GetMacAddress() const
{
  const std::optional<NETWORK::MacAddress> mac = GetMac(GetState());
  return mac ? FormatMacAddress(*mac) : std::string{};
}

std::string CNetworkInterfaces::GetNetmask() const
{
  const State state = GetState();
  const NETWORK::InterfaceInfo* iface = GetFirstConnectedInterface(state);
  const NETWORK::InterfaceAddress* address = iface ? iface->GetPrimaryAddress() : nullptr;
  if (!address || !address->address.IsIPv4())
    return {};

  return NETWORK::GetMaskByPrefixLength(address->prefixLength);
}

std::string CNetworkInterfaces::GetDefaultGateway() const
{
  const State state = GetState();
  const NETWORK::InterfaceInfo* iface = GetFirstConnectedInterface(state);
  if (!iface || iface->gateways.empty())
    return {};

  const auto ipv4 = std::ranges::find_if(iface->gateways, &NETWORK::CIpAddress::IsIPv4);
  return (ipv4 != iface->gateways.end() ? *ipv4 : iface->gateways.front()).ToString();
}

std::vector<std::string> CNetworkInterfaces::GetNameServers() const
{
  const State state = GetState();
  const NETWORK::InterfaceInfo* iface = GetFirstConnectedInterface(state);
  if (!iface)
    return {};
  if (!iface->nameServers.empty())
    return iface->nameServers;

  // A tunnel often has none of its own, so use those of the other connected interfaces.
  std::vector<std::string> servers;
  for (const auto& other : *state.interfaces)
  {
    if (!other.IsConnected())
      continue;
    for (const auto& server : other.nameServers)
    {
      if (std::ranges::find(servers, server) == servers.end())
        servers.push_back(server);
    }
  }
  return servers;
}

bool CNetworkInterfaces::HasIPAddress(std::string_view address) const
{
  const std::optional<NETWORK::CIpAddress> ip = NETWORK::CIpAddress::Parse(address);
  if (!ip)
    return false;

  const State state = GetState();
  return std::ranges::any_of(*state.interfaces,
                             [&ip](const auto& iface)
                             {
                               return std::ranges::any_of(iface.addresses, [&ip](const auto& entry)
                                                          { return entry.address == *ip; });
                             });
}

bool CNetworkInterfaces::HasInterfaceForIP(const NETWORK::CIpAddress& ip) const
{
  const State state = GetState();
  return std::ranges::any_of(
      *state.interfaces,
      [&ip](const auto& iface)
      {
        return iface.IsConnected() &&
               std::ranges::any_of(iface.addresses, [&ip](const auto& entry)
                                   { return ip.InSubnet(entry.address, entry.prefixLength); });
      });
}

bool CNetworkBase::GetHostName(std::string& hostname)
{
  char hostName[128];
  if (gethostname(hostName, sizeof(hostName)))
    return false;

#ifdef TARGET_WINDOWS
  std::string hostStr;
  g_charsetConverter.systemToUtf8(hostName, hostStr);
  hostname = hostStr;
#else
  hostname = hostName;
#endif
  return true;
}

bool CNetworkBase::IsLocalHost(const std::string& name)
{
  // An IPv6 address may come in brackets from a URL, and with a zone.
  std::string_view hostname = name;
  if (hostname.size() > 2 && hostname.front() == '[' && hostname.back() == ']')
    hostname = hostname.substr(1, hostname.size() - 2);
  hostname = hostname.substr(0, hostname.find('%'));

  if (hostname.empty())
    return false;

  if (hostname.starts_with("127.") || hostname == "::1" ||
      StringUtils::EqualsNoCase(hostname, "localhost"))
    return true;

  std::string myhostname;
  if (GetHostName(myhostname)
      && StringUtils::EqualsNoCase(hostname, myhostname))
    return true;

  UpdateInterfaces();
  return GetInterfaces().HasIPAddress(hostname);
}

std::optional<NETWORK::InterfaceInfo> CNetworkBase::GetCurrentInterface()
{
  UpdateInterfaces();
  return GetInterfaces().GetCurrent();
}

std::string CNetworkBase::GetCurrentIPAddress()
{
  UpdateInterfaces();
  return GetInterfaces().GetCurrentIPAddress();
}

std::string CNetworkBase::GetCurrentIPv4Address()
{
  const std::optional<NETWORK::InterfaceInfo> iface = GetCurrentInterface();
  const std::optional<NETWORK::CIpAddress> address =
      iface ? iface->GetAddress(NETWORK::CIpAddress::Family::IPV4) : std::nullopt;
  return address ? address->ToString() : std::string{};
}

std::string CNetworkBase::GetMacAddress()
{
  UpdateInterfaces();
  return GetInterfaces().GetMacAddress();
}

std::string CNetworkBase::GetNetmask()
{
  UpdateInterfaces();
  return GetInterfaces().GetNetmask();
}

std::string CNetworkBase::GetDefaultGateway()
{
  UpdateInterfaces();
  return GetInterfaces().GetDefaultGateway();
}

bool CNetworkBase::GetHostMacAddress(unsigned long host, std::string& mac)
{
  UpdateInterfaces();
  const std::optional<NETWORK::MacAddress> address =
      LookupHostMacAddress(NETWORK::CIpAddress::FromIPv4(static_cast<uint32_t>(host)));
  if (!address)
    return false;

  mac = FormatMacAddress(*address);
  return true;
}

bool CNetworkBase::HasInterfaceForIP(unsigned long address)
{
  return HasInterfaceForIP(NETWORK::CIpAddress::FromIPv4(htonl(address)));
}

bool CNetworkBase::HasInterfaceForIP(const NETWORK::CIpAddress& address)
{
  UpdateInterfaces();
  return GetInterfaces().HasInterfaceForIP(address);
}

std::shared_ptr<const CNetworkInterfaces::InterfaceList> CNetworkBase::GetAllInterfaces()
{
  UpdateInterfaces();
  return GetInterfaces().GetAll();
}

bool CNetworkBase::IsAvailable(void)
{
  UpdateInterfaces();
  return GetInterfaces().IsConnected();
}

bool CNetworkBase::IsConnected()
{
  UpdateInterfaces();
  return GetInterfaces().IsConnected();
}

void CNetworkBase::NetworkMessage(EMESSAGE message, int param)
{
  switch( message )
  {
    case SERVICES_UP:
      CLog::Log(LOGDEBUG, "{} - Starting network services", __FUNCTION__);
      m_services->Start();
      break;

    case INTERFACES_CHANGED:
      m_services->OnInterfacesChanged();
      break;

    case SERVICES_DOWN:
      CLog::Log(LOGDEBUG, "{} - Signaling network services to stop", __FUNCTION__);
      m_services->Stop(false); // tell network services to stop, but don't wait for them yet
      CLog::Log(LOGDEBUG, "{} - Waiting for network services to stop", __FUNCTION__);
      m_services->Stop(true); // wait for network services to stop
      break;
  }
}

bool CNetworkBase::WakeOnLan(const char* mac)
{
  int i, j, packet;
  unsigned char ethaddr[8];
  unsigned char buf [128];
  unsigned char *ptr;

  // Fetch the hardware address
  if (!in_ether(mac, ethaddr))
  {
    CLog::Log(LOGERROR, "{} - Invalid hardware address specified ({})", __FUNCTION__, mac);
    return false;
  }

  // Setup the socket
  if ((packet = socket (AF_INET, SOCK_DGRAM, IPPROTO_UDP)) < 0)
  {
    CLog::Log(LOGERROR, "{} - Unable to create socket ({})", __FUNCTION__, strerror(errno));
    return false;
  }

  // Set socket options
  struct sockaddr_in saddr;
  saddr.sin_family = AF_INET;
  saddr.sin_addr.s_addr = htonl(INADDR_BROADCAST);
  saddr.sin_port = htons(9);

  unsigned int value = 1;
  if (setsockopt (packet, SOL_SOCKET, SO_BROADCAST, (char*) &value, sizeof( unsigned int ) ) == SOCKET_ERROR)
  {
    CLog::Log(LOGERROR, "{} - Unable to set socket options ({})", __FUNCTION__, strerror(errno));
    closesocket(packet);
    return false;
  }

  // Build the magic packet (6 x 0xff + 16 x MAC address)
  ptr = buf;
  for (i = 0; i < 6; i++)
    *ptr++ = 0xff;

  for (j = 0; j < 16; j++)
    for (i = 0; i < 6; i++)
      *ptr++ = ethaddr[i];

  // Send the magic packet
  bool sent = sendto(packet, (char*)buf, 102, 0, (struct sockaddr*)&saddr, sizeof(saddr)) >= 0;
  if (!sent)
    CLog::Log(LOGERROR, "{} - Unable to send magic packet ({})", __FUNCTION__, strerror(errno));
  closesocket(packet);

  // ff02::1 reaches every node on the link of the interface the packet leaves by.
  std::vector<unsigned int> ipv6Interfaces;
  for (const auto& iface : *GetAllInterfaces())
  {
    if (iface.IsConnected() && iface.index != 0 &&
        std::ranges::any_of(iface.addresses,
                            [](const auto& entry) { return !entry.address.IsIPv4(); }))
      ipv6Interfaces.push_back(iface.index);
  }
  if (!ipv6Interfaces.empty())
  {
    const SOCKET packet6 = socket(AF_INET6, SOCK_DGRAM, IPPROTO_UDP);
    if (packet6 != INVALID_SOCKET)
    {
      sockaddr_in6 saddr6{};
      saddr6.sin6_family = AF_INET6;
      saddr6.sin6_port = htons(9);
      inet_pton(AF_INET6, "ff02::1", &saddr6.sin6_addr);
      for (const unsigned int index : ipv6Interfaces)
      {
        saddr6.sin6_scope_id = index;
        if (setsockopt(packet6, IPPROTO_IPV6, IPV6_MULTICAST_IF,
                       reinterpret_cast<const char*>(&index), sizeof(index)) == 0 &&
            sendto(packet6, (char*)buf, 102, 0, reinterpret_cast<sockaddr*>(&saddr6),
                   sizeof(saddr6)) >= 0)
          sent = true;
        else
          CLog::Log(LOGDEBUG, "{} - Unable to send magic packet on interface {} ({})", __FUNCTION__,
                    index, strerror(errno));
      }
      closesocket(packet6);
    }
  }

  if (!sent)
    return false;

  CLog::Log(LOGINFO, "{} - Magic packet send to '{}'", __FUNCTION__, mac);
  return true;
}

// ping helper
static const char* ConnectHostPort(SOCKET soc, const struct sockaddr_in& addr, struct timeval& timeOut, bool tryRead)
{
  // set non-blocking
#ifdef TARGET_WINDOWS
  u_long nonblocking = 1;
  int result = ioctlsocket(soc, FIONBIO, &nonblocking);
#else
  int result = fcntl(soc, F_SETFL, fcntl(soc, F_GETFL) | O_NONBLOCK);
#endif

  if (result != 0)
    return "set non-blocking option failed";

  result = connect(soc, (const struct sockaddr *)&addr, sizeof(addr)); // non-blocking connect, will fail ..

  if (result < 0)
  {
#ifdef TARGET_WINDOWS
    if (WSAGetLastError() != WSAEWOULDBLOCK)
#else
    if (errno != EINPROGRESS)
#endif
      return "unexpected connect fail";

    { // wait for connect to complete
      fd_set wset;
      FD_ZERO(&wset);
      FD_SET(soc, &wset);

      result = select(FD_SETSIZE, 0, &wset, 0, &timeOut);
    }

    if (result < 0)
      return "select fail";

    if (result == 0) // timeout
      return ""; // no error

    { // verify socket connection state
      int err_code = -1;
      socklen_t code_len = sizeof (err_code);

      result = getsockopt(soc, SOL_SOCKET, SO_ERROR, (char*) &err_code, &code_len);

      if (result != 0)
        return "getsockopt fail";

      if (err_code != 0)
        return ""; // no error, just not connected
    }
  }

  if (tryRead)
  {
    fd_set rset;
    FD_ZERO(&rset);
    FD_SET(soc, &rset);

    result = select(FD_SETSIZE, &rset, 0, 0, &timeOut);

    if (result > 0)
    {
      char message [32];

      result = recv(soc, message, sizeof(message), 0);
    }

    if (result == 0)
      return ""; // no reply yet

    if (result < 0)
      return "recv fail";
  }

  return 0; // success
}

bool CNetworkBase::PingHost(unsigned long ipaddr, unsigned short port, unsigned int timeOutMs, bool readability_check)
{
  if (port == 0) // use icmp ping
    return PingHost (ipaddr, timeOutMs);

  struct sockaddr_in addr;
  addr.sin_family = AF_INET;
  addr.sin_port = htons(port);
  addr.sin_addr.s_addr = ipaddr;

  SOCKET soc = socket(AF_INET, SOCK_STREAM, 0);

  const char* err_msg = "invalid socket";

  if (soc != INVALID_SOCKET)
  {
    struct timeval tmout;
    tmout.tv_sec = timeOutMs / 1000;
    tmout.tv_usec = (timeOutMs % 1000) * 1000;

    err_msg = ConnectHostPort (soc, addr, tmout, readability_check);

    (void) closesocket (soc);
  }

  if (err_msg && *err_msg)
  {
#ifdef TARGET_WINDOWS
    std::string sock_err = CWIN32Util::WUSysMsg(WSAGetLastError());
#else
    std::string sock_err = strerror(errno);
#endif

    CLog::Log(LOGERROR, "{}({}:{}) - {} ({})", __FUNCTION__, inet_ntoa(addr.sin_addr), port,
              err_msg, sock_err);
  }

  return err_msg == 0;
}

//creates, binds and listens tcp sockets on the desired port. Set bindLocal to
//true to bind to localhost only.
std::vector<SOCKET> CreateTCPServerSocket(const int port, const bool bindLocal, const int backlog, const char *callerName)
{
  std::vector<SOCKET> sockets;
  struct addrinfo* results = nullptr;

  std::string sPort = std::to_string(port);
  struct addrinfo hints = {};
  hints.ai_family = PF_UNSPEC;
  hints.ai_socktype = SOCK_STREAM;
  hints.ai_flags = AI_PASSIVE;
  hints.ai_protocol = 0;

  int error = getaddrinfo(bindLocal ? "localhost" : nullptr, sPort.c_str(), &hints, &results);
  if (error != 0)
    return sockets;

  for (struct addrinfo* result = results; result != nullptr; result = result->ai_next)
  {
    SOCKET sock = socket(result->ai_family, result->ai_socktype, result->ai_protocol);
    if (sock == INVALID_SOCKET)
      continue;

    KODI::NETWORK::SetReusePort(sock);
    KODI::NETWORK::SetIPv6Only(sock, 1);

    if (bind(sock, result->ai_addr, result->ai_addrlen) != 0)
    {
      closesocket(sock);
      CLog::Log(LOGDEBUG, "{} Server: Failed to bind {} serversocket", callerName,
                result->ai_family == AF_INET6 ? "IPv6" : "IPv4");
      continue;
    }

    if (listen(sock, backlog) == 0)
      sockets.push_back(sock);
    else
    {
      closesocket(sock);
      CLog::Log(LOGERROR, "{} Server: Failed to set listen", callerName);
    }
  }
  freeaddrinfo(results);

  if (sockets.empty())
    CLog::Log(LOGERROR, "{} Server: Failed to create serversocket(s)", callerName);

  return sockets;
}

void CNetworkBase::WaitForNet()
{
  const int timeout = CServiceBroker::GetSettingsComponent()->GetSettings()->GetInt(CSettings::SETTING_POWERMANAGEMENT_WAITFORNETWORK);
  if (timeout <= 0)
    return; // wait for network is disabled

  // check if we have at least one network interface to wait for
  UpdateInterfaces();
  if (!GetInterfaces().IsAvailable())
    return;

  CLog::Log(LOGINFO, "{}: Waiting for a network interface to come up (Timeout: {} s)", __FUNCTION__,
            timeout);

  const static int intervalMs = 200;
  const int numMaxTries = (timeout * 1000) / intervalMs;

  for(int i=0; i < numMaxTries; ++i)
  {
    if (i > 0)
      KODI::TIME::Sleep(std::chrono::milliseconds(intervalMs));

    if (IsConnected())
    {
      CLog::Log(LOGINFO, "{}: A network interface is up after waiting {} ms", __FUNCTION__,
                i * intervalMs);
      return;
    }
  }

  CLog::Log(LOGINFO, "{}: No network interface did come up within {} s... Giving up...",
            __FUNCTION__, timeout);
}
