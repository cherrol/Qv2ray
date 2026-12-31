#pragma once

#include "QvProxyConfigurator.hpp"

#include <QMap>
#include <QVariantMap>
#include <functional>

namespace qxray::components::proxy::detail
{
    // A profile is the LAN or a dial-up connection on Windows, a desktop
    // settings backend on Linux, or one network service on macOS.
    struct Profile
    {
        SystemProxyState state;
        QVariantMap settings;
        bool autoDetect = false;
    };

    struct ProxyBackend
    {
        std::function<Profile(const QString &)> read;
        // Advance current after each successful native write so a partially
        // completed operation can be rolled back without claiming other edits.
        std::function<bool(const QString &, QVariantMap &current, const QVariantMap &desired)> write;
    };

    class SystemProxySession
    {
      public:
        explicit SystemProxySession(ProxyBackend backend) : backend(std::move(backend)) {}

        bool managed();
        SystemProxyResult apply(const QStringList &profiles, bool replaceExisting,
                                const std::function<QVariantMap(const Profile &)> &makeSettings);
        SystemProxyResult restore();

      private:
        struct Change
        {
            QVariantMap previous;
            QVariantMap applied;
        };
        ProxyBackend backend;
        QMap<QString, Change> changes;
    };
} // namespace qxray::components::proxy::detail
