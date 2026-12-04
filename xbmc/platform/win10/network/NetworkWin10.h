/*
 *  Copyright (C) 2005-2018 Team Kodi
 *  This file is part of Kodi - https://kodi.tv
 *
 *  SPDX-License-Identifier: GPL-2.0-or-later
 *  See LICENSES/README.md for more information.
 */

#pragma once

#include "network/Network.h"

#include <memory>
#include <mutex>
#include <string>
#include <vector>

// clang-format off
#include <ws2ipdef.h> /* Microsoft can't write standalone headers */
#include <Iphlpapi.h> /* Microsoft can't write standalone headers */
// clang-format on
#include <IPTypes.h>
#include <winrt/Windows.Networking.Connectivity.h>

class CNetworkWin10 : public CNetworkBase
{
public:
    CNetworkWin10();
    virtual ~CNetworkWin10(void);

    std::vector<std::string> GetNameServers(void) override;

    bool PingHost(unsigned long host, unsigned int timeout_ms = 2000) override;

private:
    int GetSocket() { return m_sock; }
    void queryInterfaceList();

    static void CALLBACK OnAddressChange(PVOID context,
                                         MIB_UNICASTIPADDRESS_ROW* row,
                                         MIB_NOTIFICATION_TYPE type);

    int m_sock;
    std::mutex m_queryMutex;
    HANDLE m_addressChange{nullptr};
};

