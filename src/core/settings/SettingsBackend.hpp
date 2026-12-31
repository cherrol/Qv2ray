#pragma once
#include "base/qxrayBase.hpp"

namespace qxray::core::config
{
    bool SaveGlobalSettings();
    bool SaveGlobalSettings(const QJsonObject &settings);
    bool LocateConfiguration();
    void SetConfigDirPath(const QString &path);
    bool CheckSettingsPathAvailability(const QString &_path, bool checkExistingConfig);
#ifdef qxray_HAS_BUNDLED_XRAY
    void RepairBundledXrayPaths(qxrayConfig_Kernel &kernel, const QString &configDir, const QString &bundledCore, const QString &bundledAssets);
#endif
#if defined(Q_OS_LINUX) && defined(qxray_BUNDLED_CORES)
    // AppImage mount directories change between launches. Move saved paths below
    // the portable core directory to the bundle that is currently running.
    QString RebaseBundledCorePath(const QString &savedPath, const QString &applicationDirPath);
#endif
} // namespace qxray::core::config

namespace qxray
{
    // Extra header for QvConfigUpgrade.cpp
    QJsonObject UpgradeSettingsVersion(int fromVersion, int toVersion, const QJsonObject &root);
} // namespace qxray

using namespace qxray::core;
using namespace qxray::core::config;
