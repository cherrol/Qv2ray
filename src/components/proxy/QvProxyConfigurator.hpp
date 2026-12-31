#pragma once
#include <QHostAddress>
#include <QObject>
#include <QString>
#include <QStringList>
//
namespace qxray::components::proxy
{
    enum class SystemProxyError
    {
        NoError,
        InvalidArgument,
        UnsupportedPlatform, /**< The requested proxy type is not supported on this platform (e.g. SOCKS-only on Windows). */
        CommandNotFound,     /**< No supported system proxy backend/tool could be found. */
        CommandFailed,       /**< A native settings command/API failed. */
        SystemError,
    };

    /**
     * Structured result of setting or clearing the system proxy.
     *
     * success: true when the requested operation was fully applied.
     * changed: true when at least one native setting API/command succeeded
     *          during this call (may be true on a partial failure).
     * error/errorMessage: failure category and a human readable description.
     */
    struct SystemProxyResult
    {
        bool success = false;
        bool changed = false;
        SystemProxyError error = SystemProxyError::NoError;
        QString errorMessage;
    };

    /**
     * Snapshot of the current user's actual system proxy settings.
     *
     * known is false when the platform backend could not be queried.
     * enabled is true when a manual proxy or a PAC auto-config URL is active;
     * auto-detect alone is not treated as an enabled proxy.
     */
    struct SystemProxyState
    {
        bool known = false;
        bool manualEnabled = false;
        bool autoConfigEnabled = false;
        QString proxyServer;
        QString autoConfigUrl;

        bool enabled() const
        {
            return manualEnabled || autoConfigEnabled;
        }
    };

    SystemProxyState QuerySystemProxyState();

    /**
     * Pure helper exposed for tests. flags uses the Windows
     * INTERNET_PER_CONN_FLAGS bits: DIRECT=0x1, PROXY=0x2,
     * AUTO_PROXY_URL=0x4, AUTO_DETECT=0x8.
     */
    bool EvaluateSystemProxyFlags(quint32 flags, const QString &proxyServer, const QString &autoConfigUrl);

    /**
     * Format a host and port the way Windows stores manual proxy servers,
     * bracketing IPv6 literals (e.g. "[::1]:8889").
     */
    QString FormatWindowsProxyServer(const QString &address, int port);

    // Only settings this process actually changed can be restored. None of
    // these functions clear an unrelated proxy, even after a failed query.
    bool HasManagedSystemProxy();
    SystemProxyResult ClearSystemProxy();
    SystemProxyResult SetSystemProxy(const QString &address, int httpPort, int socksPort, bool replaceExisting = false);
} // namespace qxray::components::proxy

using namespace qxray::components;
using namespace qxray::components::proxy;
