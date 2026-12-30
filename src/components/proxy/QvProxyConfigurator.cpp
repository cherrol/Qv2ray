#include "QvProxyConfigurator.hpp"

#include "base/qxrayBase.hpp"
#include "components/plugins/QvPluginHost.hpp"
#include "utils/QvHelpers.hpp"
#include <QHostAddress>
#include <QProcess>
#include <QSettings>
#include <QStandardPaths>
#include <vector>
#ifdef Q_OS_WIN
//
#include <Windows.h>
//
#include <WinInet.h>
#include <ras.h>
#include <raserror.h>
#endif

#define QV_MODULE_NAME "SystemProxy"

namespace qxray::components::proxy
{
    namespace
    {
        void NotifySystemProxyEvent(bool set, int httpPort, int socksPort)
        {
            if (!PluginHost)
            {
                LOG("PluginHost is not available, skipping system proxy event.");
                return;
            }
            if (set)
            {
                QMap<Events::SystemProxy::SystemProxyType, int> portSettings;
                if (httpPort > 0 && httpPort < 65536)
                    portSettings.insert(Events::SystemProxy::SystemProxyType::SystemProxy_HTTP, httpPort);
                if (socksPort > 0 && socksPort < 65536)
                    portSettings.insert(Events::SystemProxy::SystemProxyType::SystemProxy_SOCKS, socksPort);
                PluginHost->SendEvent({ portSettings, Events::SystemProxy::SystemProxyStateType::SetProxy });
            }
            else
            {
                PluginHost->SendEvent(
                    Events::SystemProxy::EventObject{ {}, Events::SystemProxy::SystemProxyStateType::ClearProxy });
            }
        }
    } // namespace

#if !defined(Q_OS_WIN)
    namespace
    {
        struct CommandResult
        {
            bool ok = false;
            QString error;
            QByteArray standardOutput;
        };

        CommandResult RunCommand(const QString &program, const QStringList &args, int timeoutMs = 10000)
        {
            CommandResult result;
            const QString executable = QStandardPaths::findExecutable(program);
            if (executable.isEmpty())
            {
                result.error = QStringLiteral("Executable not found: %1").arg(program);
                return result;
            }
            QProcess process;
            process.start(executable, args);
            if (!process.waitForStarted(3000))
            {
                result.error = QStringLiteral("Failed to start %1: %2").arg(program, process.errorString());
                return result;
            }
            if (!process.waitForFinished(timeoutMs))
            {
                process.kill();
                process.waitForFinished(1000);
                result.error = QStringLiteral("%1 timed out").arg(program);
                return result;
            }
            result.standardOutput = process.readAllStandardOutput();
            if (process.exitStatus() != QProcess::NormalExit)
            {
                result.error = QStringLiteral("%1 crashed").arg(program);
                return result;
            }
            if (process.exitCode() != 0)
            {
                QString stderrText = QString::fromLocal8Bit(process.readAllStandardError()).trimmed();
                result.error = QStringLiteral("%1 exited with code %2").arg(program).arg(process.exitCode());
                if (!stderrText.isEmpty())
                    result.error += QStringLiteral(": ") + stderrText;
                return result;
            }
            result.ok = true;
            return result;
        }
    } // namespace
#endif

#if defined(Q_OS_LINUX)
    namespace
    {
        struct ProxyAction
        {
            QString program;
            QStringList args;
            bool required = true;
        };

        bool IsKdeDesktop()
        {
            const auto desktops = qEnvironmentVariable("XDG_CURRENT_DESKTOP").split(':', Qt::SkipEmptyParts);
            for (const auto &desktop : desktops)
            {
                if (desktop.compare("KDE", Qt::CaseInsensitive) == 0 || desktop.compare("plasma", Qt::CaseInsensitive) == 0)
                    return true;
            }
            if (!qEnvironmentVariableIsEmpty("KDE_FULL_SESSION"))
                return true;
            const auto sessionDesktop = qEnvironmentVariable("XDG_SESSION_DESKTOP");
            return sessionDesktop.compare("KDE", Qt::CaseInsensitive) == 0 || sessionDesktop.compare("plasma", Qt::CaseInsensitive) == 0;
        }

        // Plasma 6 ships kwriteconfig6; Plasma 5 ships kwriteconfig5.
        QString FindKWriteConfigTool()
        {
            const auto sessionVersion = qEnvironmentVariable("KDE_SESSION_VERSION");
            QStringList candidates;
            if (sessionVersion == "6")
                candidates << "kwriteconfig6" << "kwriteconfig5";
            else if (sessionVersion == "5")
                candidates << "kwriteconfig5" << "kwriteconfig6";
            else
                candidates << "kwriteconfig6" << "kwriteconfig5";
            for (const auto &candidate : candidates)
            {
                const auto path = QStandardPaths::findExecutable(candidate);
                if (!path.isEmpty())
                {
                    LOG("Using KDE config tool: " + path);
                    return path;
                }
            }
            return {};
        }

        void AppendKdeActions(QList<ProxyAction> &actions, const QString &kwriteConfig, const QString &configPath, const QString &address,
                              bool hasHTTP, int httpPort, bool hasSOCKS, int socksPort)
        {
            if (hasHTTP)
            {
                for (const auto &protocol : QStringList{ "http", "ftp", "https" })
                {
                    actions << ProxyAction{ kwriteConfig,
                                            { "--file", configPath + "/kioslaverc", //
                                              "--group", "Proxy Settings",          //
                                              "--key", protocol + "Proxy",          //
                                              "http://" + address + " " + QSTRN(httpPort) } };
                }
            }
            if (hasSOCKS)
            {
                actions << ProxyAction{ kwriteConfig,
                                        { "--file", configPath + "/kioslaverc", //
                                          "--group", "Proxy Settings",          //
                                          "--key", "socksProxy",                //
                                          "socks://" + address + " " + QSTRN(socksPort) } };
            }
            actions << ProxyAction{ kwriteConfig,
                                    { "--file", configPath + "/kioslaverc", //
                                      "--group", "Proxy Settings",          //
                                      "--key", "ProxyType", "1" } };
            // Notify kioslaves to reload the system proxy configuration. Some
            // Plasma installations do not ship dbus-send, so this is optional.
            if (!QStandardPaths::findExecutable("dbus-send").isEmpty())
            {
                actions << ProxyAction{ "dbus-send",
                                        { "--type=signal", "/KIO/Scheduler",                 //
                                          "org.kde.KIO.Scheduler.reparseSlaveConfiguration", //
                                          "string:''" },
                                        false };
            }
        }

        void AppendGSettingsProxyActions(QList<ProxyAction> &actions, const QString &address, bool hasHTTP, int httpPort, bool hasSOCKS,
                                         int socksPort, bool required)
        {
            if (hasHTTP)
            {
                for (const auto &protocol : QStringList{ "http", "ftp", "https" })
                {
                    actions << ProxyAction{ "gsettings",
                                            { "set", "org.gnome.system.proxy." + protocol, "host", address },
                                            required };
                    actions << ProxyAction{ "gsettings",
                                            { "set", "org.gnome.system.proxy." + protocol, "port", QSTRN(httpPort) },
                                            required };
                }
            }
            if (hasSOCKS)
            {
                actions << ProxyAction{ "gsettings", { "set", "org.gnome.system.proxy.socks", "host", address }, required };
                actions << ProxyAction{ "gsettings", { "set", "org.gnome.system.proxy.socks", "port", QSTRN(socksPort) }, required };
            }
            actions << ProxyAction{ "gsettings", { "set", "org.gnome.system.proxy", "mode", "manual" }, required };
        }
    } // namespace
#endif

#ifdef Q_OS_MACOS
    namespace
    {
        bool GetMacOSNetworkServices(QStringList *services, QString *error)
        {
            const auto result = RunCommand("/usr/sbin/networksetup", { "-listallnetworkservices" });
            if (!result.ok)
            {
                *error = result.error;
                return false;
            }
            const auto lines = SplitLines(QString::fromLocal8Bit(result.standardOutput));
            services->clear();
            // Start from 1 since the first line is the header.
            for (auto i = 1; i < lines.count(); i++)
            {
                const auto service = lines[i].trimmed();
                // * means disabled.
                if (!service.isEmpty() && !service.startsWith("*"))
                    services->append(service);
            }
            LOG("Found " + QSTRN(services->size()) + " network services: " + services->join(";"));
            return true;
        }
    } // namespace
#endif

#ifdef Q_OS_WIN
#define NO_CONST(expr) const_cast<wchar_t *>(expr)
    namespace
    {
        ///
        /// INTERNAL FUNCTION
        SystemProxyState __QueryProxyOptions()
        {
            SystemProxyState state;
            INTERNET_PER_CONN_OPTION_LIST List{};
            INTERNET_PER_CONN_OPTION Option[5]{};
            //
            unsigned long nSize = sizeof(INTERNET_PER_CONN_OPTION_LIST);
            Option[0].dwOption = INTERNET_PER_CONN_AUTOCONFIG_URL;
            Option[1].dwOption = INTERNET_PER_CONN_AUTODISCOVERY_FLAGS;
            Option[2].dwOption = INTERNET_PER_CONN_FLAGS;
            Option[3].dwOption = INTERNET_PER_CONN_PROXY_BYPASS;
            Option[4].dwOption = INTERNET_PER_CONN_PROXY_SERVER;
            //
            List.dwSize = sizeof(INTERNET_PER_CONN_OPTION_LIST);
            List.pszConnection = nullptr; // NO_CONST(DEFAULT_CONNECTION_NAME);
            List.dwOptionCount = 5;
            List.dwOptionError = 0;
            List.pOptions = Option;

            if (!InternetQueryOption(nullptr, INTERNET_OPTION_PER_CONNECTION_OPTION, &List, &nSize))
            {
                LOG("InternetQueryOption failed, GLE=" + QSTRN(GetLastError()));
                return state;
            }

            const QString autoConfigUrl = Option[0].Value.pszValue != nullptr ? QString::fromWCharArray(Option[0].Value.pszValue) : QString();
            const quint32 flags = static_cast<quint32>(Option[2].Value.dwValue);
            const QString proxyServer = Option[4].Value.pszValue != nullptr ? QString::fromWCharArray(Option[4].Value.pszValue) : QString();

            state.known = true;
            state.manualEnabled = (flags & PROXY_TYPE_PROXY) != 0 && !proxyServer.trimmed().isEmpty();
            state.autoConfigEnabled = (flags & PROXY_TYPE_AUTO_PROXY_URL) != 0 && !autoConfigUrl.trimmed().isEmpty();
            state.proxyServer = proxyServer.trimmed();
            state.autoConfigUrl = autoConfigUrl.trimmed();

            LOG("System default proxy info:");

            if (!autoConfigUrl.isEmpty())
                LOG(autoConfigUrl);

            if ((flags & PROXY_TYPE_AUTO_PROXY_URL) == PROXY_TYPE_AUTO_PROXY_URL)
            {
                LOG("PROXY_TYPE_AUTO_PROXY_URL");
            }

            if ((flags & PROXY_TYPE_AUTO_DETECT) == PROXY_TYPE_AUTO_DETECT)
            {
                LOG("PROXY_TYPE_AUTO_DETECT");
            }

            if ((flags & PROXY_TYPE_DIRECT) == PROXY_TYPE_DIRECT)
            {
                LOG("PROXY_TYPE_DIRECT");
            }

            if ((flags & PROXY_TYPE_PROXY) == PROXY_TYPE_PROXY)
            {
                LOG("PROXY_TYPE_PROXY");
            }

            if (!proxyServer.isEmpty())
                LOG(proxyServer);

            if (Option[0].Value.pszValue != nullptr)
            {
                GlobalFree(Option[0].Value.pszValue);
            }

            if (Option[3].Value.pszValue != nullptr)
            {
                GlobalFree(Option[3].Value.pszValue);
            }

            if (Option[4].Value.pszValue != nullptr)
            {
                GlobalFree(Option[4].Value.pszValue);
            }

            return state;
        }

        bool __SetProxyOptions(LPCWSTR proxy_full_addr, bool isPAC, bool *changed, QString *error)
        {
            INTERNET_PER_CONN_OPTION_LIST list{};
            DWORD dwBufSize = sizeof(list);
            // Fill the list structure.
            list.dwSize = sizeof(list);
            // NULL == LAN, otherwise connectoid name.
            list.pszConnection = nullptr;

            std::vector<INTERNET_PER_CONN_OPTION> options;
            if (nullptr == proxy_full_addr)
            {
                LOG("Clearing system proxy");
                options.resize(1);
                // Set flags.
                options[0].dwOption = INTERNET_PER_CONN_FLAGS;
                options[0].Value.dwValue = PROXY_TYPE_DIRECT;
            }
            else if (isPAC)
            {
                LOG("Setting system proxy for PAC");
                options.resize(2);
                // Set flags.
                options[0].dwOption = INTERNET_PER_CONN_FLAGS;
                options[0].Value.dwValue = PROXY_TYPE_DIRECT | PROXY_TYPE_AUTO_PROXY_URL;
                // Set proxy name.
                options[1].dwOption = INTERNET_PER_CONN_AUTOCONFIG_URL;
                options[1].Value.pszValue = const_cast<LPWSTR>(proxy_full_addr);
            }
            else
            {
                LOG("Setting system proxy for Global Proxy");
                options.resize(2);
                // Set flags.
                options[0].dwOption = INTERNET_PER_CONN_FLAGS;
                options[0].Value.dwValue = PROXY_TYPE_DIRECT | PROXY_TYPE_PROXY;
                // Set proxy name.
                options[1].dwOption = INTERNET_PER_CONN_PROXY_SERVER;
                options[1].Value.pszValue = const_cast<LPWSTR>(proxy_full_addr);
            }
            list.dwOptionCount = static_cast<DWORD>(options.size());
            list.pOptions = options.data();

            bool allOk = true;
            // Set proxy for LAN.
            if (!InternetSetOption(nullptr, INTERNET_OPTION_PER_CONNECTION_OPTION, &list, dwBufSize))
            {
                const auto gle = GetLastError();
                LOG("InternetSetOption failed for LAN, GLE=" + QSTRN(gle));
                *error = QStringLiteral("InternetSetOption failed for LAN connection, error %1").arg(gle);
                allOk = false;
            }
            else if (changed)
            {
                *changed = true;
            }

            RASENTRYNAME entry{};
            entry.dwSize = sizeof(entry);
            std::vector<RASENTRYNAME> entries;
            DWORD size = sizeof(entry), count = 0;
            LPRASENTRYNAME entryAddr = &entry;
            auto ret = RasEnumEntries(nullptr, nullptr, entryAddr, &size, &count);
            if (ERROR_BUFFER_TOO_SMALL == ret)
            {
                entries.resize(count > 0 ? count : 1);
                entries[0].dwSize = sizeof(RASENTRYNAME);
                entryAddr = entries.data();
                ret = RasEnumEntries(nullptr, nullptr, entryAddr, &size, &count);
            }
            if (ERROR_SUCCESS != ret && ERROR_NO_MORE_ITEMS != ret)
            {
                LOG("Failed to list entry names, error " + QSTRN(ret));
                if (allOk)
                {
                    *error = QStringLiteral("Failed to enumerate RAS entries, error %1").arg(ret);
                    allOk = false;
                }
                else
                {
                    *error += QStringLiteral("; Failed to enumerate RAS entries, error %1").arg(ret);
                }
            }
            else if (ERROR_SUCCESS == ret)
            {
                // Set proxy for each connectoid.
                for (DWORD i = 0; i < count; ++i)
                {
                    list.pszConnection = entryAddr[i].szEntryName;
                    if (!InternetSetOption(nullptr, INTERNET_OPTION_PER_CONNECTION_OPTION, &list, dwBufSize))
                    {
                        const auto gle = GetLastError();
                        LOG("InternetSetOption failed for connectoid " + QString::fromWCharArray(list.pszConnection) + ", GLE=" + QSTRN(gle));
                        if (allOk)
                            *error = QStringLiteral("InternetSetOption failed for connectoid %1, error %2")
                                         .arg(QString::fromWCharArray(list.pszConnection))
                                         .arg(gle);
                        else
                            *error += QStringLiteral("; InternetSetOption failed for connectoid %1, error %2")
                                          .arg(QString::fromWCharArray(list.pszConnection))
                                          .arg(gle);
                        allOk = false;
                    }
                    else if (changed)
                    {
                        *changed = true;
                    }
                }
            }

            InternetSetOption(nullptr, INTERNET_OPTION_SETTINGS_CHANGED, nullptr, 0);
            InternetSetOption(nullptr, INTERNET_OPTION_REFRESH, nullptr, 0);
            return allOk;
        }
    } // namespace
#endif

    bool EvaluateSystemProxyFlags(quint32 flags, const QString &proxyServer, const QString &autoConfigUrl)
    {
        constexpr quint32 PROXY_FLAG_PROXY = 0x2;
        constexpr quint32 PROXY_FLAG_AUTO_PROXY_URL = 0x4;
        const bool manual = (flags & PROXY_FLAG_PROXY) != 0 && !proxyServer.trimmed().isEmpty();
        const bool automatic = (flags & PROXY_FLAG_AUTO_PROXY_URL) != 0 && !autoConfigUrl.trimmed().isEmpty();
        return manual || automatic;
    }

    QString FormatWindowsProxyServer(const QString &address, int port)
    {
        const QString trimmedAddress = address.trimmed();
        const QHostAddress ha(trimmedAddress);
        if (ha.protocol() == QAbstractSocket::IPv6Protocol)
            return "[" + ha.toString() + "]:" + QSTRN(port);
        return trimmedAddress + ":" + QSTRN(port);
    }

    SystemProxyState QuerySystemProxyState()
    {
#ifdef Q_OS_WIN
        return __QueryProxyOptions();
#elif defined(Q_OS_LINUX)
        SystemProxyState state;
        if (IsKdeDesktop())
        {
            const auto configPath = QStandardPaths::writableLocation(QStandardPaths::ConfigLocation);
            QSettings settings(configPath + "/kioslaverc", QSettings::IniFormat);
            settings.beginGroup("Proxy Settings");
            state.known = true;
            const int proxyType = settings.value("ProxyType", 0).toInt();
            state.manualEnabled = proxyType == 1;
            state.autoConfigEnabled = proxyType == 2;
            if (state.manualEnabled)
            {
                QString hostPort = settings.value("httpProxy", QString()).toString().trimmed();
                const int scheme = hostPort.indexOf("://");
                if (scheme >= 0)
                    hostPort = hostPort.mid(scheme + 3);
                const int space = hostPort.lastIndexOf(' ');
                if (space >= 0)
                    hostPort[space] = ':';
                state.proxyServer = hostPort.trimmed();
            }
            return state;
        }

        if (QStandardPaths::findExecutable("gsettings").isEmpty())
            return state;
        const auto modeResult = RunCommand("gsettings", { "get", "org.gnome.system.proxy", "mode" });
        if (!modeResult.ok)
            return state;
        const QString mode = QString::fromLocal8Bit(modeResult.standardOutput).trimmed().remove('\'').remove('"');
        state.known = true;
        state.manualEnabled = mode == "manual";
        state.autoConfigEnabled = mode == "auto";
        if (state.autoConfigEnabled)
        {
            const auto urlResult = RunCommand("gsettings", { "get", "org.gnome.system.proxy", "autoconfig-url" });
            if (urlResult.ok)
                state.autoConfigUrl = QString::fromLocal8Bit(urlResult.standardOutput).trimmed().remove('\'').remove('"');
        }
        else if (state.manualEnabled)
        {
            const auto hostResult = RunCommand("gsettings", { "get", "org.gnome.system.proxy.http", "host" });
            const auto portResult = RunCommand("gsettings", { "get", "org.gnome.system.proxy.http", "port" });
            if (hostResult.ok && portResult.ok)
            {
                const QString host = QString::fromLocal8Bit(hostResult.standardOutput).trimmed().remove('\'').remove('"');
                const int port = QString::fromLocal8Bit(portResult.standardOutput).trimmed().toInt();
                if (!host.isEmpty() && port > 0)
                    state.proxyServer = FormatWindowsProxyServer(host, port);
            }
        }
        return state;
#elif defined(Q_OS_MACOS)
        SystemProxyState state;
        QStringList services;
        QString listError;
        if (!GetMacOSNetworkServices(&services, &listError))
            return state;
        state.known = true;
        for (const auto &service : services)
        {
            const auto autoResult = RunCommand("/usr/sbin/networksetup", { "-getautoproxyurl", service });
            if (autoResult.ok)
            {
                bool autoEnabled = false;
                QString autoUrl;
                const auto lines = SplitLines(QString::fromLocal8Bit(autoResult.standardOutput));
                for (const auto &line : lines)
                {
                    const auto trimmed = line.trimmed();
                    if (trimmed.startsWith("Enabled: "))
                        autoEnabled = trimmed.mid(9).compare("Yes", Qt::CaseInsensitive) == 0;
                    else if (trimmed.startsWith("URL: "))
                        autoUrl = trimmed.mid(5).trimmed();
                }
                if (autoEnabled && !autoUrl.isEmpty() && autoUrl != "(null)")
                {
                    state.autoConfigEnabled = true;
                    state.autoConfigUrl = autoUrl;
                }
            }
            for (const auto &command : QStringList{ "-getwebproxy", "-getsecurewebproxy" })
            {
                const auto result = RunCommand("/usr/sbin/networksetup", { command, service });
                if (!result.ok)
                    continue;
                bool proxyEnabled = false;
                QString host;
                int port = 0;
                const auto lines = SplitLines(QString::fromLocal8Bit(result.standardOutput));
                for (const auto &line : lines)
                {
                    const auto trimmed = line.trimmed();
                    if (trimmed.startsWith("Enabled: "))
                        proxyEnabled = trimmed.mid(9).compare("Yes", Qt::CaseInsensitive) == 0;
                    else if (trimmed.startsWith("Server: "))
                        host = trimmed.mid(8).trimmed();
                    else if (trimmed.startsWith("Port: "))
                        port = trimmed.mid(6).trimmed().toInt();
                }
                if (proxyEnabled && !host.isEmpty() && port > 0)
                {
                    state.manualEnabled = true;
                    state.proxyServer = FormatWindowsProxyServer(host, port);
                    break;
                }
            }
            if (state.enabled())
                break;
        }
        return state;
#else
        return {};
#endif
    }

    SystemProxyResult SetSystemProxy(const QString &address, int httpPort, int socksPort)
    {
        LOG("Setting up System Proxy");
        SystemProxyResult result;
        const QString proxyAddress = address.trimmed();
        const bool hasHTTP = (httpPort > 0 && httpPort < 65536);
        const bool hasSOCKS = (socksPort > 0 && socksPort < 65536);

        if (proxyAddress.isEmpty())
        {
            result.error = SystemProxyError::InvalidArgument;
            result.errorMessage = QStringLiteral("Proxy address is empty.");
            return result;
        }

#ifdef Q_OS_WIN
        if (!hasHTTP)
        {
            // Windows' system proxy supports HTTP/HTTPS (and PAC) only. A
            // SOCKS-only request cannot be represented, but any proxy left
            // behind from an earlier connection must still be cleared and
            // plugins must be told about the change.
            LOG("Windows system proxy requires an HTTP inbound; clearing any existing system proxy.");
            const auto clearResult = ClearSystemProxy();
            result.changed = clearResult.changed;
            result.success = false;
            if (!clearResult.success)
            {
                result.error = SystemProxyError::SystemError;
                result.errorMessage = QStringLiteral("Windows system proxy requires an HTTP inbound (SOCKS-only is not supported), "
                                                     "and clearing the previous system proxy failed: ") +
                                      clearResult.errorMessage;
            }
            else
            {
                result.error = hasSOCKS ? SystemProxyError::UnsupportedPlatform : SystemProxyError::InvalidArgument;
                result.errorMessage = hasSOCKS ? QStringLiteral("Windows system proxy requires an HTTP inbound; SOCKS-only proxy is not supported. "
                                                                 "The existing system proxy was cleared.")
                                               : QStringLiteral("Neither HTTP nor SOCKS inbound is enabled. The existing system proxy was cleared.");
            }
            return result;
        }
        LOG("qxray will set system proxy to use HTTP");
#else
        if (!hasHTTP && !hasSOCKS)
        {
            LOG("Neither HTTP nor SOCKS inbound is enabled; clearing any existing system proxy.");
            const auto clearResult = ClearSystemProxy();
            result.changed = clearResult.changed;
            result.success = false;
            if (!clearResult.success)
            {
                result.error = SystemProxyError::SystemError;
                result.errorMessage = QStringLiteral("Neither HTTP nor SOCKS inbound is enabled, and clearing the previous system proxy failed: ") +
                                      clearResult.errorMessage;
            }
            else
            {
                result.error = SystemProxyError::InvalidArgument;
                result.errorMessage = QStringLiteral("Neither HTTP nor SOCKS inbound is enabled. The existing system proxy was cleared.");
            }
            return result;
        }
        if (hasHTTP)
        {
            LOG("qxray will set system proxy to use HTTP");
        }
        if (hasSOCKS)
        {
            LOG("qxray will set system proxy to use SOCKS");
        }
#endif

#ifdef Q_OS_WIN
        // Many programs do not recognize IPv6 proxy server strings, so
        // FormatWindowsProxyServer brackets the IPv6 literal.
        const QString proxyString = FormatWindowsProxyServer(proxyAddress, httpPort);

        LOG("Windows proxy string: " + proxyString);
        const auto wideProxy = proxyString.toStdWString();
        //
        __QueryProxyOptions();

        bool changed = false;
        QString error;
        const bool ok = __SetProxyOptions(wideProxy.c_str(), false, &changed, &error);

        __QueryProxyOptions();
        result.changed = changed;
        if (!ok)
        {
            LOG("Failed to set proxy: " + error);
            result.error = SystemProxyError::SystemError;
            result.errorMessage = error.isEmpty() ? QStringLiteral("Failed to apply Windows system proxy settings.") : error;
            return result;
        }
        result.success = true;
#elif defined(Q_OS_LINUX)
        const bool isKDE = IsKdeDesktop();
        const auto configPath = QStandardPaths::writableLocation(QStandardPaths::ConfigLocation);
        const QString kwriteConfig = isKDE ? FindKWriteConfigTool() : QString();
        const bool hasGSettings = !QStandardPaths::findExecutable("gsettings").isEmpty();
        QList<ProxyAction> actions;

        if (isKDE && !kwriteConfig.isEmpty())
        {
            AppendKdeActions(actions, kwriteConfig, configPath, proxyAddress, hasHTTP, httpPort, hasSOCKS, socksPort);
            // Also configure the GNOME/GTK proxy schema (best effort) for GTK
            // applications running under Plasma.
            if (hasGSettings)
                AppendGSettingsProxyActions(actions, proxyAddress, hasHTTP, httpPort, hasSOCKS, socksPort, false);
        }
        else if (hasGSettings)
        {
            // Non-KDE desktops (GNOME, Unity, Cinnamon, ...) and KDE sessions
            // without kwriteconfig available fall back to gsettings.
            if (isKDE)
                LOG("kwriteconfig6/kwriteconfig5 not found, falling back to gsettings.");
            AppendGSettingsProxyActions(actions, proxyAddress, hasHTTP, httpPort, hasSOCKS, socksPort, true);
        }
        else
        {
            result.error = SystemProxyError::CommandNotFound;
            result.errorMessage = QStringLiteral("No supported system proxy backend found (need kwriteconfig6, kwriteconfig5 or gsettings).");
            return result;
        }

        // Execute every action; optional actions (dbus-send, GTK gsettings on
        // KDE) do not fail the whole operation.
        QStringList errors;
        bool requiredFailed = false;
        bool changed = false;
        for (const auto &action : actions)
        {
            const auto commandResult = RunCommand(action.program, action.args);
            DEBUG(QString("[%1] Program: %2, Args: %3")
                      .arg(commandResult.ok ? 0 : 1)
                      .arg(action.program)
                      .arg(action.args.join(";")));
            if (!commandResult.ok)
            {
                LOG(QString("System proxy command failed: %1 (args: %2)").arg(commandResult.error).arg(action.args.join(";")));
                if (action.required)
                {
                    requiredFailed = true;
                    errors << commandResult.error;
                }
                continue;
            }
            if (action.program != "dbus-send")
                changed = true;
        }

        result.changed = changed;
        if (requiredFailed)
        {
            LOG("Something wrong when setting proxies: " + errors.join("; "));
            result.error = SystemProxyError::CommandFailed;
            result.errorMessage = errors.join("; ");
            return result;
        }
        result.success = true;
#else
        QStringList services;
        QString listError;
        if (!GetMacOSNetworkServices(&services, &listError))
        {
            LOG("Failed to list network services: " + listError);
            result.error = SystemProxyError::CommandFailed;
            result.errorMessage = listError;
            return result;
        }
        if (services.isEmpty())
        {
            result.error = SystemProxyError::SystemError;
            result.errorMessage = QStringLiteral("No enabled macOS network services found.");
            return result;
        }

        QStringList errors;
        bool changed = false;
        auto execute = [&](const QStringList &args) -> bool {
            const auto commandResult = RunCommand("/usr/sbin/networksetup", args);
            if (!commandResult.ok)
            {
                LOG("networksetup failed: " + commandResult.error + " (args: " + args.join(";") + ")");
                errors << commandResult.error;
                return false;
            }
            changed = true;
            return true;
        };

        for (const auto &service : services)
        {
            LOG("Setting proxy for interface: " + service);
            const auto port = QSTRN(httpPort);
            const auto socks = QSTRN(socksPort);
            if (hasHTTP)
            {
                // Configure the proxy first, only enable it when that succeeded.
                if (execute({ "-setwebproxy", service, proxyAddress, port }))
                    execute({ "-setwebproxystate", service, "on" });
                if (execute({ "-setsecurewebproxy", service, proxyAddress, port }))
                    execute({ "-setsecurewebproxystate", service, "on" });
            }
            if (hasSOCKS)
            {
                if (execute({ "-setsocksfirewallproxy", service, proxyAddress, socks }))
                    execute({ "-setsocksfirewallproxystate", service, "on" });
            }
        }

        result.changed = changed;
        if (!errors.isEmpty())
        {
            result.error = SystemProxyError::CommandFailed;
            result.errorMessage = errors.join("; ");
            return result;
        }
        result.success = true;
#endif
        //
        // Trigger plugin events only after the system proxy was applied.
        NotifySystemProxyEvent(true, hasHTTP ? httpPort : 0, hasSOCKS ? socksPort : 0);
        return result;
    }

    SystemProxyResult ClearSystemProxy()
    {
        LOG("Clearing System Proxy");
        SystemProxyResult result;

#ifdef Q_OS_WIN
        bool changed = false;
        QString error;
        const bool ok = __SetProxyOptions(nullptr, false, &changed, &error);
        result.changed = changed;
        if (!ok)
        {
            LOG("Failed to clear proxy: " + error);
            result.error = SystemProxyError::SystemError;
            result.errorMessage = error.isEmpty() ? QStringLiteral("Failed to clear Windows system proxy settings.") : error;
            return result;
        }
        result.success = true;
#elif defined(Q_OS_LINUX)
        const bool isKDE = IsKdeDesktop();
        const auto configRoot = QStandardPaths::writableLocation(QStandardPaths::ConfigLocation);
        const QString kwriteConfig = isKDE ? FindKWriteConfigTool() : QString();
        const bool hasGSettings = !QStandardPaths::findExecutable("gsettings").isEmpty();
        QList<ProxyAction> actions;

        if (isKDE && !kwriteConfig.isEmpty())
        {
            actions << ProxyAction{ kwriteConfig,
                                    { "--file", configRoot + "/kioslaverc", //
                                      "--group", "Proxy Settings",          //
                                      "--key", "ProxyType", "0" } };
            if (!QStandardPaths::findExecutable("dbus-send").isEmpty())
            {
                actions << ProxyAction{ "dbus-send",
                                        { "--type=signal", "/KIO/Scheduler",                 //
                                          "org.kde.KIO.Scheduler.reparseSlaveConfiguration", //
                                          "string:''" },
                                        false };
            }
            if (hasGSettings)
            {
                actions << ProxyAction{ "gsettings", { "set", "org.gnome.system.proxy", "mode", "none" }, false };
            }
        }
        else if (hasGSettings)
        {
            if (isKDE)
                LOG("kwriteconfig6/kwriteconfig5 not found, falling back to gsettings.");
            actions << ProxyAction{ "gsettings", { "set", "org.gnome.system.proxy", "mode", "none" }, true };
        }
        else
        {
            result.error = SystemProxyError::CommandNotFound;
            result.errorMessage = QStringLiteral("No supported system proxy backend found (need kwriteconfig6, kwriteconfig5 or gsettings).");
            return result;
        }

        QStringList errors;
        bool requiredFailed = false;
        bool changed = false;
        for (const auto &action : actions)
        {
            const auto commandResult = RunCommand(action.program, action.args);
            DEBUG(QString("[%1] Program: %2, Args: %3")
                      .arg(commandResult.ok ? 0 : 1)
                      .arg(action.program)
                      .arg(action.args.join(";")));
            if (!commandResult.ok)
            {
                LOG(QString("System proxy command failed: %1 (args: %2)").arg(commandResult.error).arg(action.args.join(";")));
                if (action.required)
                {
                    requiredFailed = true;
                    errors << commandResult.error;
                }
                continue;
            }
            if (action.program != "dbus-send")
                changed = true;
        }

        result.changed = changed;
        if (requiredFailed)
        {
            result.error = SystemProxyError::CommandFailed;
            result.errorMessage = errors.join("; ");
            return result;
        }
        result.success = true;
#else
        QStringList services;
        QString listError;
        if (!GetMacOSNetworkServices(&services, &listError))
        {
            LOG("Failed to list network services: " + listError);
            result.error = SystemProxyError::CommandFailed;
            result.errorMessage = listError;
            return result;
        }

        QStringList errors;
        bool changed = false;
        auto execute = [&](const QStringList &args) -> bool {
            const auto commandResult = RunCommand("/usr/sbin/networksetup", args);
            if (!commandResult.ok)
            {
                LOG("networksetup failed: " + commandResult.error + " (args: " + args.join(";") + ")");
                errors << commandResult.error;
                return false;
            }
            changed = true;
            return true;
        };

        for (const auto &service : services)
        {
            LOG("Clearing proxy for interface: " + service);
            execute({ "-setautoproxystate", service, "off" });
            execute({ "-setwebproxystate", service, "off" });
            execute({ "-setsecurewebproxystate", service, "off" });
            execute({ "-setsocksfirewallproxystate", service, "off" });
        }

        result.changed = changed;
        if (!errors.isEmpty())
        {
            result.error = SystemProxyError::CommandFailed;
            result.errorMessage = errors.join("; ");
            return result;
        }
        result.success = true;
#endif
        //
        // Trigger plugin events only after the system proxy was cleared.
        NotifySystemProxyEvent(false, 0, 0);
        return result;
    }
} // namespace qxray::components::proxy
