#include "NetworkDiagnostics.hpp"

#include <QtGlobal>

#ifdef Q_OS_WIN
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <netioapi.h>
#else
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>
#include <cstring>
#include <string>
#endif

namespace qxray::components::latency
{
    int NetworkDiagnostics::detectLocalMtu()
    {
#ifdef Q_OS_WIN
        MIB_IPFORWARD_ROW2 route{};
        SOCKADDR_INET destination{};
        destination.si_family = AF_INET;
        destination.Ipv4.sin_family = AF_INET;
        destination.Ipv4.sin_addr.S_un.S_addr = htonl(0x01010101u); // 1.1.1.1
        SOCKADDR_INET source{};
        if (GetBestRoute2(nullptr, 0, nullptr, &destination, 0, &route, &source) == NO_ERROR)
        {
            MIB_IPINTERFACE_ROW iface{};
            InitializeIpInterfaceEntry(&iface);
            iface.Family = AF_INET;
            iface.InterfaceLuid = route.InterfaceLuid;
            iface.InterfaceIndex = route.InterfaceIndex;
            if (GetIpInterfaceEntry(&iface) == NO_ERROR && iface.NlMtu > 0)
                return static_cast<int>(iface.NlMtu);
        }
        return 0;
#else
        struct ifaddrs *interfaces = nullptr;
        if (getifaddrs(&interfaces) != 0)
            return 0;
        int fallbackMtu = 0;
        int preferredMtu = 0;
        for (auto *entry = interfaces; entry != nullptr; entry = entry->ifa_next)
        {
            if (!entry->ifa_name || !entry->ifa_addr)
                continue;
            if (!(entry->ifa_flags & IFF_UP) || (entry->ifa_flags & IFF_LOOPBACK))
                continue;
            const int fd = ::socket(AF_INET, SOCK_DGRAM, 0);
            if (fd < 0)
                continue;
            struct ifreq request{};
            std::strncpy(request.ifr_name, entry->ifa_name, IFNAMSIZ - 1);
            int mtu = 0;
            if (ioctl(fd, SIOCGIFMTU, &request) == 0 && request.ifr_mtu > 0)
                mtu = request.ifr_mtu;
            ::close(fd);
            if (mtu <= 0)
                continue;
            if (fallbackMtu == 0)
                fallbackMtu = mtu;
            if (entry->ifa_addr->sa_family == AF_INET)
            {
                const std::string name(entry->ifa_name);
                const bool tunnel = name.rfind("tun", 0) == 0 || name.rfind("utun", 0) == 0 || name.rfind("wg", 0) == 0 || name.rfind("ppp", 0) == 0;
                if (tunnel || preferredMtu == 0)
                    preferredMtu = mtu;
                if (tunnel)
                    break;
            }
        }
        freeifaddrs(interfaces);
        return preferredMtu > 0 ? preferredMtu : fallbackMtu;
#endif
    }
} // namespace qxray::components::latency
