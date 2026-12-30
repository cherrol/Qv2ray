#pragma once
#include <QString>
#include <utility>
namespace qxray::components::port
{
    /**
     * Result of a TCP port availability probe.
     *
     * This is a transient probe: the TCP listener is opened and immediately
     * closed again, so an Available result only means that nothing could be
     * bound to the probed address/port family at that instant. Another process
     * may take the port right afterwards, and a port bound on a different
     * address (or a UDP only socket) may not be visible to this check.
     */
    enum class PortStatus
    {
        Available,       /**< The port could be bound at probe time. */
        Occupied,        /**< Binding failed because the address/port is already in use. */
        InvalidArgument, /**< Invalid IP address or port number. */
        BindError,       /**< Any other bind failure (permission, unavailable address, ...). */
    };

    struct PortCheckResult
    {
        PortStatus status = PortStatus::BindError;
        QString errorString;

        bool isAvailable() const noexcept
        {
            return status == PortStatus::Available;
        }
        bool isOccupied() const noexcept
        {
            return status == PortStatus::Occupied;
        }
        explicit operator bool() const noexcept
        {
            return isAvailable();
        }
    };

    PortCheckResult CheckTCPPortStatus(const QString &addr, int port);
    inline PortCheckResult CheckTCPPortStatus(std::pair<QString, int> config)
    {
        return CheckTCPPortStatus(config.first, config.second);
    }
} // namespace qxray::components::port
