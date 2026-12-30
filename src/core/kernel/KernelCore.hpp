#pragma once

#include "base/models/QvSettingsObject.hpp"

#include <QJsonObject>
#include <QString>
#include <QStringList>

namespace qxray::core::kernel
{
    using qxray::base::config::CoreType;

    struct KernelInvocation
    {
        QStringList versionArgs;
        QStringList runArgs;
        QStringList validateArgs;
    };

    // Human readable name for logs and the Preferences UI.
    QString CoreDisplayName(CoreType type);
    bool IsXrayCore(CoreType type);

    // Infer the implementation from an executable name. Returns the Xray
    // default when the name does not identify a known core.
    CoreType DetectCoreTypeFromExecutable(const QString &executablePath);

    // Implementation used for newly created configurations. It follows the
    // compiled-in default core path (Xray-core by default) unless
    // qxray_DEFAULT_CORE_TYPE overrides it (useful for packages with an
    // executable not named xray/v2ray).
    CoreType DefaultCoreType();

    // Build the version/run/config-test command lines for a core type.
    KernelInvocation BuildKernelInvocation(CoreType type, const QString &configPath = {});

    // Apply compatibility transformations to a generated configuration for the
    // selected core (for example, modern Xray replaced the legacy nested
    // outbound settings with flat fields and the legacy "xtls" stream security
    // with TLS + xtls-rprx-vision).
    // Returns true when the configuration was modified.
    bool NormalizeConfigForCore(QJsonObject &root, CoreType type);

    // Whether the output of the core's version command identifies the
    // selected implementation.
    bool CoreVersionOutputMatches(CoreType type, const QString &output);
} // namespace qxray::core::kernel
