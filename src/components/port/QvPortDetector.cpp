#include "QvPortDetector.hpp"

#include <QAbstractSocket>
#include <QHostAddress>
#include <QTcpServer>

namespace qxray::components::port
{
    PortCheckResult CheckTCPPortStatus(const QString &addr, int port)
    {
        PortCheckResult result;
        if (port < 1 || port > 65535)
        {
            result.status = PortStatus::InvalidArgument;
            result.errorString = QStringLiteral("Invalid port number: %1").arg(port);
            return result;
        }

        QHostAddress address(addr.trimmed());
        if (address.isNull() || address.protocol() == QAbstractSocket::UnknownNetworkLayerProtocol)
        {
            result.status = PortStatus::InvalidArgument;
            result.errorString = QStringLiteral("Invalid IP address: %1").arg(addr);
            return result;
        }
        QTcpServer server;
        if (address == QHostAddress::AnyIPv4 || address == QHostAddress::AnyIPv6)
        {
            address = QHostAddress::Any;
        }
        if (server.listen(address, static_cast<quint16>(port)))
        {
            // Release the probe socket immediately. This check is inherently
            // transient: the port can be claimed again before the kernel binds it.
            server.close();
            result.status = PortStatus::Available;
            return result;
        }

        result.errorString = server.errorString();
        if (result.errorString.isEmpty())
            result.errorString = QStringLiteral("Unable to bind %1:%2").arg(addr).arg(port);
        if (server.serverError() == QAbstractSocket::AddressInUseError)
            result.status = PortStatus::Occupied;
        else
            result.status = PortStatus::BindError;
        return result;
    }

} // namespace qxray::components::port
