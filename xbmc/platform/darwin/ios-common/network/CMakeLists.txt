set(SOURCES ../../../posix/network/KernelNetwork.cpp
            ../../../posix/network/bsd/KernelNetworkBsd.cpp
            NetworkIOS.mm)

set(HEADERS NetworkIOS.h
            route.h)

core_add_library(platform_ios_network)
