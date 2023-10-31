/*
 *  Copyright (C) 2005-2018 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#include "NetworkUtils.h"

#include <cstring>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>

using namespace KODI;

std::string NETWORK::GetIpStr(const struct sockaddr* sa)
{
  if (!sa)
    return "";

  std::string buffer;
  switch (sa->sa_family)
  {
    case AF_INET:
    {
      buffer.resize(INET_ADDRSTRLEN);
      if (!inet_ntop(AF_INET, &reinterpret_cast<const struct sockaddr_in*>(sa)->sin_addr,
                     buffer.data(), buffer.length()))
        return "";
      break;
    }
    case AF_INET6:
    {
      buffer.resize(INET6_ADDRSTRLEN);
      if (!inet_ntop(AF_INET6, &reinterpret_cast<const struct sockaddr_in6*>(sa)->sin6_addr,
                     buffer.data(), buffer.length()))
        return "";
      break;
    }
    default:
      return "";
  }

  buffer.resize(std::strlen(buffer.c_str()));
  return buffer;
}

std::string NETWORK::GetMaskByPrefixLength(uint8_t prefixLength)
{
  if (prefixLength > 32)
    return "";

  // Shifting a 32-bit value by 32 is undefined, so /0 is handled on its own.
  const uint32_t mask = prefixLength == 0 ? 0 : ~uint32_t{0} << (32 - prefixLength);

  struct sockaddr_in sa;
  sa.sin_family = AF_INET;
  sa.sin_addr.s_addr = htonl(mask);

  return NETWORK::GetIpStr(reinterpret_cast<struct sockaddr*>(&sa));
}
