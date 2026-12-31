#include "QvProxyConfigurator.hpp"
#include "SystemProxySession.hpp"

#include "base/qxrayBase.hpp"
#include "components/plugins/QvPluginHost.hpp"
#include "utils/QvHelpers.hpp"

#ifdef Q_OS_WIN
#include <Windows.h>
#include <WinInet.h>
#include <ras.h>
#include <raserror.h>
#include <vector>
#elif defined(Q_OS_LINUX)
#include <QProcess>
#include <QStandardPaths>
#elif defined(Q_OS_MACOS)
#include <QScopeGuard>
#include <Security/Authorization.h>
#include <SystemConfiguration/SystemConfiguration.h>
#include <memory>
#endif

#define QV_MODULE_NAME "SystemProxy"

namespace qxray::components::proxy
{
    namespace detail
    {
        bool SystemProxySession::managed()
        {
            // A temporary read failure must never authorise a write. Keep the
            // original snapshot for the next explicit restore attempt.
            for (auto it = changes.begin(); it != changes.end();)
            {
                const auto current = backend.read(it.key());
                if (current.state.known && current.settings != it->applied)
                    it = changes.erase(it);
                else
                    ++it;
            }
            return !changes.isEmpty();
        }

        SystemProxyResult SystemProxySession::apply(const QStringList &profiles, bool replaceExisting,
                                                    const std::function<QVariantMap(const Profile &)> &makeSettings)
        {
            if (profiles.isEmpty())
                return { false, false, SystemProxyError::CommandNotFound, QStringLiteral("No supported system proxy backend found.") };
            if (!changes.isEmpty())
            {
                const auto released = restore();
                if (!released.success)
                    return released;
            }

            // Preflight all profiles before changing any. Automatic mode
            // leaves an existing manual proxy, PAC or auto-discovery alone.
            QMap<QString, Change> planned;
            for (const auto &id : profiles)
            {
                const auto before = backend.read(id);
                if (!before.state.known)
                    return { false, false, SystemProxyError::SystemError, QStringLiteral("Cannot read the current system proxy settings.") };
                if (!replaceExisting && (before.state.enabled() || before.autoDetect))
                    return { true, false, SystemProxyError::NoError, {} };
                const auto desired = makeSettings(before);
                if (desired != before.settings)
                    planned.insert(id, { before.settings, desired });
            }

            for (auto it = planned.cbegin(); it != planned.cend(); ++it)
            {
                const auto current = backend.read(it.key());
                auto applied = it->previous;
                const bool ok = current.state.known && current.settings == it->previous &&
                                backend.write(it.key(), applied, it->applied);
                if (applied != it->previous)
                    changes.insert(it.key(), { it->previous, applied });
                const auto verified = backend.read(it.key());
                if (!ok || !verified.state.known || verified.settings != it->applied)
                {
                    const bool changed = !changes.isEmpty();
                    const auto rollback = restore();
                    return { false, changed, SystemProxyError::SystemError,
                             rollback.success ? QStringLiteral("Cannot apply the requested system proxy settings.")
                                              : QStringLiteral("Cannot apply the proxy or fully restore the previous settings.") };
                }
            }
            return { true, !changes.isEmpty(), SystemProxyError::NoError, {} };
        }

        SystemProxyResult SystemProxySession::restore()
        {
            bool changed = false;
            for (auto it = changes.begin(); it != changes.end();)
            {
                const auto current = backend.read(it.key());
                if (!current.state.known)
                {
                    ++it;
                    continue;
                }
                // Another application may have taken over just one service.
                // Release it permanently and independently check the others.
                if (current.settings == it->applied)
                {
                    const auto before = it->applied;
                    const bool ok = backend.write(it.key(), it->applied, it->previous);
                    changed |= it->applied != before;
                    const auto verified = backend.read(it.key());
                    if (!ok || !verified.state.known || verified.settings != it->previous)
                    {
                        ++it;
                        continue;
                    }
                }
                it = changes.erase(it);
            }
            if (!changes.isEmpty())
                return { false, changed, SystemProxyError::SystemError, QStringLiteral("Could not restore the previous system proxy settings.") };
            return { true, changed, SystemProxyError::NoError, {} };
        }
    } // namespace detail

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

        using detail::Profile;

        struct Endpoint
        {
            QString address;
            int httpPort;
            int socksPort;
        };

#ifdef Q_OS_WIN
        QStringList ProfileIds()
        {
            // The empty identifier selects the default LAN connection.
            QStringList ids{ QString() };
            std::vector<RASENTRYNAMEW> entries(1);
            entries.front().dwSize = sizeof(RASENTRYNAMEW);
            DWORD size = sizeof(RASENTRYNAMEW), count = 0;
            auto result = RasEnumEntriesW(nullptr, nullptr, entries.data(), &size, &count);
            if (result == ERROR_BUFFER_TOO_SMALL)
            {
                entries.resize((size + sizeof(RASENTRYNAMEW) - 1) / sizeof(RASENTRYNAMEW));
                result = RasEnumEntriesW(nullptr, nullptr, entries.data(), &size, &count);
            }
            if (result == ERROR_SUCCESS)
            {
                for (DWORD i = 0; i < count; ++i)
                    ids.append(QString::fromWCharArray(entries[i].szEntryName));
            }
            else if (result != ERROR_NO_MORE_ITEMS)
                return {};
            return ids;
        }

        Profile ReadProfile(const QString &id)
        {
            INTERNET_PER_CONN_OPTIONW options[3]{};
            options[0].dwOption = INTERNET_PER_CONN_FLAGS;
            options[1].dwOption = INTERNET_PER_CONN_PROXY_SERVER;
            options[2].dwOption = INTERNET_PER_CONN_AUTOCONFIG_URL;
            auto name = id.toStdWString();
            INTERNET_PER_CONN_OPTION_LISTW list{ sizeof(list), id.isEmpty() ? nullptr : name.data(), 3, 0, options };
            DWORD size = sizeof(list);
            Profile profile;
            if (InternetQueryOptionW(nullptr, INTERNET_OPTION_PER_CONNECTION_OPTION, &list, &size))
            {
                const auto flags = options[0].Value.dwValue;
                auto &state = profile.state;
                state.known = true;
                state.proxyServer = QString::fromWCharArray(options[1].Value.pszValue);
                state.autoConfigUrl = QString::fromWCharArray(options[2].Value.pszValue);
                state.manualEnabled = (flags & PROXY_TYPE_PROXY) && !state.proxyServer.trimmed().isEmpty();
                state.autoConfigEnabled = (flags & PROXY_TYPE_AUTO_PROXY_URL) && !state.autoConfigUrl.trimmed().isEmpty();
                profile.autoDetect = (flags & PROXY_TYPE_AUTO_DETECT) != 0;
                profile.settings = { { "flags", static_cast<quint32>(flags) }, { "server", state.proxyServer }, { "pac", state.autoConfigUrl } };
            }
            GlobalFree(options[1].Value.pszValue);
            GlobalFree(options[2].Value.pszValue);
            return profile;
        }

        QVariantMap DesiredSettings(const Profile &profile, const Endpoint &endpoint)
        {
            auto settings = profile.settings;
            settings["flags"] = static_cast<quint32>(PROXY_TYPE_DIRECT | PROXY_TYPE_PROXY);
            settings["server"] = FormatWindowsProxyServer(endpoint.address, endpoint.httpPort);
            return settings;
        }

        bool WriteProfile(const QString &id, QVariantMap &current, const QVariantMap &desired)
        {
            // Leave the PAC URL and bypass list intact. Only the flags and
            // server string need changing, including for a PAC restoration.
            auto name = id.toStdWString();
            auto server = desired.value("server").toString().toStdWString();
            INTERNET_PER_CONN_OPTIONW options[2]{};
            options[0].dwOption = INTERNET_PER_CONN_FLAGS;
            options[0].Value.dwValue = desired.value("flags").toUInt();
            options[1].dwOption = INTERNET_PER_CONN_PROXY_SERVER;
            options[1].Value.pszValue = server.data();
            INTERNET_PER_CONN_OPTION_LISTW list{ sizeof(list), id.isEmpty() ? nullptr : name.data(), 2, 0, options };
            if (!InternetSetOptionW(nullptr, INTERNET_OPTION_PER_CONNECTION_OPTION, &list, sizeof(list)))
                return false;
            current = desired;
            InternetSetOptionW(nullptr, INTERNET_OPTION_SETTINGS_CHANGED, nullptr, 0);
            InternetSetOptionW(nullptr, INTERNET_OPTION_REFRESH, nullptr, 0);
            return true;
        }
#elif defined(Q_OS_LINUX)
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

        QStringList ProfileIds()
        {
            if (IsKdeDesktop())
            {
                const QStringList versions = qEnvironmentVariable("KDE_SESSION_VERSION") == "5" ? QStringList{ "5", "6" } : QStringList{ "6", "5" };
                for (const auto &version : versions)
                    if (!QStandardPaths::findExecutable("kwriteconfig" + version).isEmpty() &&
                        !QStandardPaths::findExecutable("kreadconfig" + version).isEmpty())
                        return { "kde" + version };
            }
            if (!QStandardPaths::findExecutable("gsettings").isEmpty())
                return { "gnome" };
            return {};
        }

        bool RunCommand(const QString &program, const QStringList &args, QString *output = nullptr)
        {
            QProcess process;
            process.start(program, args);
            if (!process.waitForStarted(1000) || !process.waitForFinished(3000))
            {
                process.kill();
                process.waitForFinished(1000);
                return false;
            }
            if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0)
                return false;
            if (output)
                *output = QString::fromUtf8(process.readAllStandardOutput()).trimmed();
            return true;
        }

        QStringList KdeArgs(const QString &key)
        {
            return { "--file", "kioslaverc", "--group", "Proxy Settings", "--key", key };
        }

        QString Unquote(const QString &value)
        {
            return value.size() >= 2 && (value.startsWith('\'') || value.startsWith('"')) ? value.mid(1, value.size() - 2) : value;
        }

        Profile ReadProfile(const QString &id)
        {
            Profile profile;
            auto &state = profile.state;
            auto &settings = profile.settings;
            if (id.startsWith("kde"))
            {
                for (const auto &key : QStringList{ "httpProxy", "httpsProxy", "ftpProxy", "socksProxy", "ProxyType", "Proxy Config Script" })
                {
                    auto args = KdeArgs(key);
                    args << "--default" << "__qxray_missing__";
                    QString value;
                    if (!RunCommand("kreadconfig" + id.right(1), args, &value))
                        return {};
                    settings.insert(key, value == "__qxray_missing__" ? QVariant{} : QVariant(value));
                }
                const int mode = settings.value("ProxyType").toInt();
                state.manualEnabled = mode == 1;
                state.autoConfigEnabled = mode == 2;
                profile.autoDetect = mode != 0 && mode != 1 && mode != 2;
                state.autoConfigUrl = settings.value("Proxy Config Script").toString();
                state.proxyServer = settings.value("httpProxy").toString().section("://", -1).replace(' ', ':');
            }
            else
            {
                // Keep the GVariant literals intact so restoring a string
                // never requires decoding and re-escaping user data.
                QString listing;
                if (!RunCommand("gsettings", { "list-recursively", "org.gnome.system.proxy" }, &listing))
                    return {};
                const QStringList keys{ "mode", "autoconfig-url", "http.host", "http.port", "https.host", "https.port",
                                        "ftp.host", "ftp.port", "socks.host", "socks.port", "http.use-authentication", "use-same-proxy" };
                for (const auto &line : listing.split('\n'))
                {
                    const auto schema = line.section(' ', 0, 0);
                    const auto name = line.section(' ', 1, 1);
                    const auto key = schema == "org.gnome.system.proxy" ? name : schema.section('.', -1) + "." + name;
                    if (keys.contains(key))
                        settings[key] = line.section(' ', 2);
                }
                for (const auto &key : keys)
                    if (!settings.contains(key) && key != "use-same-proxy" && key != "http.use-authentication")
                        return {};
                const auto mode = Unquote(settings.value("mode").toString());
                state.manualEnabled = mode == "manual";
                state.autoConfigEnabled = mode == "auto";
                if (!state.manualEnabled && !state.autoConfigEnabled && mode != "none")
                    return {};
                state.autoConfigUrl = Unquote(settings.value("autoconfig-url").toString());
                const auto host = Unquote(settings.value("http.host").toString());
                if (!host.isEmpty())
                    state.proxyServer = FormatWindowsProxyServer(host, settings.value("http.port").toInt());
            }
            state.known = true;
            return profile;
        }

        QVariantMap DesiredSettings(const Profile &profile, const Endpoint &endpoint)
        {
            auto settings = profile.settings;
            const bool kde = settings.contains("ProxyType");
            for (const auto &protocol : QStringList{ "http", "https", "ftp", "socks" })
            {
                const bool socks = protocol == "socks";
                const auto port = socks ? endpoint.socksPort : endpoint.httpPort;
                if (kde)
                {
                    const auto scheme = socks ? QStringLiteral("socks://") : QStringLiteral("http://");
                    settings[protocol + "Proxy"] = port ? scheme + endpoint.address + " " + QString::number(port) : QString();
                }
                else
                {
                    settings[protocol + ".host"] = port ? "'" + endpoint.address + "'" : QStringLiteral("''");
                    if (port)
                        settings[protocol + ".port"] = QString::number(port);
                }
            }
            if (kde)
                settings["ProxyType"] = QStringLiteral("1");
            else
            {
                settings["mode"] = QStringLiteral("'manual'");
                for (const auto &key : QStringList{ "use-same-proxy", "http.use-authentication" })
                    if (settings.contains(key))
                        settings[key] = QStringLiteral("false");
            }
            return settings;
        }

        bool WriteProfile(const QString &id, QVariantMap &current, const QVariantMap &desired)
        {
            const bool kde = id.startsWith("kde");
            const auto mode = kde ? QStringLiteral("ProxyType") : QStringLiteral("mode");
            auto keys = desired.keys();
            keys.removeAll(mode);
            // Configure endpoints before enabling manual mode. Disable it
            // first when returning to a PAC or to direct access.
            if (desired.value(mode).toString() == (kde ? "1" : "'manual'"))
                keys.append(mode);
            else
                keys.prepend(mode);
            for (const auto &key : keys)
            {
                const auto value = desired.value(key);
                if (value == current.value(key))
                    continue;
                if (kde)
                {
                    auto args = KdeArgs(key);
                    args << (value.isValid() ? value.toString() : QStringLiteral("--delete"));
                    if (!RunCommand("kwriteconfig" + id.right(1), args))
                        return false;
                }
                else
                {
                    QString schema = "org.gnome.system.proxy";
                    if (key.contains('.'))
                        schema += "." + key.section('.', 0, 0);
                    if (!RunCommand("gsettings", { "set", schema, key.section('.', -1), value.toString() }))
                        return false;
                }
                current[key] = value;
            }
            if (kde && !QStandardPaths::findExecutable("dbus-send").isEmpty())
                RunCommand("dbus-send", { "--type=signal", "/KIO/Scheduler", "org.kde.KIO.Scheduler.reparseSlaveConfiguration", "string:" });
            return true;
        }
#elif defined(Q_OS_MACOS)
        template<typename T>
        auto OwnedCF(T object)
        {
            return std::unique_ptr<std::remove_pointer_t<T>, decltype(&CFRelease)>(object, &CFRelease);
        }

        QStringList ProfileIds()
        {
            auto prefs = OwnedCF(SCPreferencesCreate(nullptr, CFSTR("qxray"), nullptr));
            if (!prefs)
                return {};
            auto network = OwnedCF(SCNetworkSetCopyCurrent(prefs.get()));
            if (!network)
                return {};
            auto services = OwnedCF(SCNetworkSetCopyServices(network.get()));
            if (!services)
                return {};
            QStringList ids;
            for (CFIndex i = 0; i < CFArrayGetCount(services.get()); ++i)
            {
                auto service = static_cast<SCNetworkServiceRef>(CFArrayGetValueAtIndex(services.get(), i));
                if (!SCNetworkServiceGetEnabled(service))
                    continue;
                auto protocol = OwnedCF(SCNetworkServiceCopyProtocol(service, kSCNetworkProtocolTypeProxies));
                if (protocol && SCNetworkProtocolGetEnabled(protocol.get()))
                    ids.append(QString::fromCFString(SCNetworkServiceGetServiceID(service)));
            }
            return ids;
        }

        auto ProxyProtocol(SCPreferencesRef prefs, const QString &id)
        {
            auto serviceId = OwnedCF(id.toCFString());
            auto service = OwnedCF(SCNetworkServiceCopy(prefs, serviceId.get()));
            return OwnedCF(service ? SCNetworkServiceCopyProtocol(service.get(), kSCNetworkProtocolTypeProxies) : nullptr);
        }

        Profile MacProfile(SCNetworkProtocolRef protocol)
        {
            Profile profile;
            if (!protocol)
                return profile;
            const auto values = SCNetworkProtocolGetConfiguration(protocol);
            // Preserve all unrelated keys, including exceptions and credentials.
            for (const auto &key : QStringList{ "HTTPEnable", "HTTPProxy", "HTTPPort", "HTTPSEnable", "HTTPSProxy", "HTTPSPort",
                                               "SOCKSEnable", "SOCKSProxy", "SOCKSPort", "ProxyAutoConfigEnable",
                                               "ProxyAutoConfigURLString", "ProxyAutoDiscoveryEnable" })
            {
                auto nativeKey = OwnedCF(key.toCFString());
                const auto value = values ? CFDictionaryGetValue(values, nativeKey.get()) : nullptr;
                QVariant setting;
                if (value)
                {
                    if (CFGetTypeID(value) == CFStringGetTypeID())
                        setting = QString::fromCFString(static_cast<CFStringRef>(value));
                    else if (CFGetTypeID(value) == CFNumberGetTypeID())
                    {
                        int number = 0;
                        if (!CFNumberGetValue(static_cast<CFNumberRef>(value), kCFNumberIntType, &number))
                            return {};
                        setting = number;
                    }
                    else
                        return {};
                }
                profile.settings.insert(key, setting);
            }
            auto &state = profile.state;
            state.known = true;
            state.autoConfigEnabled = profile.settings.value("ProxyAutoConfigEnable").toBool();
            state.autoConfigUrl = profile.settings.value("ProxyAutoConfigURLString").toString();
            profile.autoDetect = profile.settings.value("ProxyAutoDiscoveryEnable").toBool();
            for (const auto &type : QStringList{ "HTTP", "HTTPS", "SOCKS" })
            {
                if (profile.settings.value(type + "Enable").toBool())
                {
                    state.manualEnabled = true;
                    state.proxyServer = FormatWindowsProxyServer(profile.settings.value(type + "Proxy").toString(),
                                                                 profile.settings.value(type + "Port").toInt());
                    break;
                }
            }
            return profile;
        }

        Profile ReadProfile(const QString &id)
        {
            auto prefs = OwnedCF(SCPreferencesCreate(nullptr, CFSTR("qxray"), nullptr));
            if (!prefs)
                return {};
            auto protocol = ProxyProtocol(prefs.get(), id);
            return MacProfile(protocol.get());
        }

        QVariantMap DesiredSettings(const Profile &profile, const Endpoint &endpoint)
        {
            auto settings = profile.settings;
            settings["ProxyAutoConfigEnable"] = 0;
            settings["ProxyAutoDiscoveryEnable"] = 0;
            for (const auto &type : QStringList{ "HTTP", "HTTPS", "SOCKS" })
            {
                const auto port = type == "SOCKS" ? endpoint.socksPort : endpoint.httpPort;
                settings[type + "Enable"] = port ? 1 : 0;
                if (port)
                {
                    settings[type + "Proxy"] = endpoint.address;
                    settings[type + "Port"] = port;
                }
            }
            return settings;
        }

        struct SystemAuthorization
        {
            AuthorizationRef value = nullptr;
            SystemAuthorization() { AuthorizationCreate(nullptr, nullptr, kAuthorizationFlagDefaults, &value); }
            ~SystemAuthorization()
            {
                if (value)
                    AuthorizationFree(value, kAuthorizationFlagDefaults);
            }
        };

        bool WriteProfile(const QString &id, QVariantMap &current, const QVariantMap &desired)
        {
            static SystemAuthorization authorization;
            if (!authorization.value)
                return false;
            auto prefs = OwnedCF(SCPreferencesCreateWithAuthorization(nullptr, CFSTR("qxray"), nullptr, authorization.value));
            if (!prefs || !SCPreferencesLock(prefs.get(), false))
                return false;
            const auto unlock = qScopeGuard([&] { SCPreferencesUnlock(prefs.get()); });
            auto protocol = ProxyProtocol(prefs.get(), id);
            if (!protocol || MacProfile(protocol.get()).settings != current)
                return false;
            const auto old = SCNetworkProtocolGetConfiguration(protocol.get());
            auto edit = OwnedCF(old ? CFDictionaryCreateMutableCopy(nullptr, 0, old)
                                    : CFDictionaryCreateMutable(nullptr, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks));
            if (!edit)
                return false;
            for (auto it = desired.cbegin(); it != desired.cend(); ++it)
            {
                if (current.value(it.key()) == it.value())
                    continue;
                auto key = OwnedCF(it.key().toCFString());
                if (!it->isValid())
                    CFDictionaryRemoveValue(edit.get(), key.get());
                else if (it->typeId() == QMetaType::QString)
                {
                    auto value = OwnedCF(it->toString().toCFString());
                    CFDictionarySetValue(edit.get(), key.get(), value.get());
                }
                else
                {
                    const int number = it->toInt();
                    auto value = OwnedCF(CFNumberCreate(nullptr, kCFNumberIntType, &number));
                    CFDictionarySetValue(edit.get(), key.get(), value.get());
                }
            }
            if (!SCNetworkProtocolSetConfiguration(protocol.get(), edit.get()) || !SCPreferencesCommitChanges(prefs.get()))
                return false;
            current = desired;
            return SCPreferencesApplyChanges(prefs.get());
        }
#else
        QStringList ProfileIds() { return {}; }
        Profile ReadProfile(const QString &) { return {}; }
        QVariantMap DesiredSettings(const Profile &, const Endpoint &) { return {}; }
        bool WriteProfile(const QString &, QVariantMap &, const QVariantMap &) { return false; }
#endif

        detail::SystemProxySession &Session()
        {
            static detail::SystemProxySession session({ ReadProfile, WriteProfile });
            return session;
        }
    } // namespace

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
        SystemProxyState state;
        for (const auto &id : ProfileIds())
        {
            state = ReadProfile(id).state;
            if (!state.known || state.enabled())
                break;
        }
        return state;
    }

    bool HasManagedSystemProxy()
    {
        return Session().managed();
    }

    SystemProxyResult SetSystemProxy(const QString &address, int httpPort, int socksPort, bool replaceExisting)
    {
        Endpoint endpoint{ address.trimmed(), httpPort, socksPort };
        if (endpoint.address.isEmpty())
            return { false, false, SystemProxyError::InvalidArgument, QStringLiteral("Proxy address is empty.") };
        if (httpPort < 0 || httpPort > 65535 || socksPort < 0 || socksPort > 65535 || (!httpPort && !socksPort))
            return { false, false, SystemProxyError::InvalidArgument, QStringLiteral("Invalid proxy port.") };
#ifdef Q_OS_WIN
        if (!httpPort)
            return { false, false, SystemProxyError::UnsupportedPlatform, QStringLiteral("Windows system proxy requires an HTTP inbound.") };
#endif
        const auto result = Session().apply(ProfileIds(), replaceExisting, [&](const Profile &profile) {
            return DesiredSettings(profile, endpoint);
        });
        if (result.success && result.changed)
            NotifySystemProxyEvent(true, httpPort, socksPort);
        return result;
    }

    SystemProxyResult ClearSystemProxy()
    {
        const auto result = Session().restore();
        if (result.success && result.changed)
            NotifySystemProxyEvent(false, 0, 0);
        return result;
    }
} // namespace qxray::components::proxy
