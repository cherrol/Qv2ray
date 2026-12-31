#pragma once
//
#include <QMap>
#include <QtCore>
#include <algorithm>
#include <ctime>
#include <iostream>
#include <optional>
#include <vector>
// Base support.
#include "base/JsonHelpers.hpp"
#include "base/qxrayFeatures.hpp"
#include "base/qxrayLog.hpp"
// Code Models
#include "base/qxrayBaseApplication.hpp"
#include "base/models/CoreObjectModels.hpp"
#include "base/models/QvConfigIdentifier.hpp"
#include "base/models/QvRuntimeConfig.hpp"
#include "base/models/QvSafeType.hpp"
#include "base/models/QvSettingsObject.hpp"
#include "base/models/QvStartupConfig.hpp"

using namespace qxray;
using namespace qxray::base;
using namespace qxray::base::safetype;
using namespace qxray::base::config;
using namespace qxray::base::objects;
using namespace qxray::base::objects::protocol;
using namespace qxray::base::objects::transfer;

#define qxray_BUILD_INFO QString(_qxray_BUILD_INFO_STR_)
#define qxray_BUILD_EXTRA_INFO QString(_qxray_BUILD_EXTRA_INFO_STR_)

// Base folder suffix.
#ifdef QT_DEBUG
#define qxray_CONFIG_DIR_SUFFIX "_debug/"
#define _BOMB_ (static_cast<QObject *>(nullptr)->event(nullptr))
#else
#define _BOMB_
#define qxray_CONFIG_DIR_SUFFIX "/"
#endif

#ifdef Q_OS_WIN
#define qxray_EXECUTABLE_SUFFIX ".exe"
#else
#define qxray_EXECUTABLE_SUFFIX ""
#endif

#ifdef Q_OS_WIN
#define qxray_LIBRARY_SUFFIX ".dll"
#else
#define qxray_LIBRARY_SUFFIX ".so"
#endif

// Get Configured Config Dir Path
#define qxray_CONFIG_DIR (QvCoreApplication->ConfigPath)
#define qxray_CONFIG_FILE (qxray_CONFIG_DIR + "qxray.conf")
#define qxray_CONNECTIONS_DIR (qxray_CONFIG_DIR + "connections/")
#define qxray_PLUGIN_SETTINGS_DIR (qxray_CONFIG_DIR + "plugin_settings/")
#define qxray_CONFIG_FILE_EXTENSION ".qxray.json"
#define qxray_GENERATED_DIR (qxray_CONFIG_DIR + "generated/")

#if !defined(qxray_DEFAULT_VCORE_PATH) && !defined(qxray_DEFAULT_VASSETS_PATH)
#ifdef Q_OS_WIN
#define qxray_HAS_BUNDLED_XRAY
#define qxray_DEFAULT_VASSETS_PATH (QCoreApplication::applicationDirPath() + "/core/xray/")
#define qxray_DEFAULT_VCORE_PATH (QCoreApplication::applicationDirPath() + "/core/xray/xray" qxray_EXECUTABLE_SUFFIX)
#elif defined(Q_OS_LINUX) && defined(qxray_BUNDLED_CORES)
#define qxray_HAS_BUNDLED_XRAY
#define qxray_DEFAULT_VASSETS_PATH (QCoreApplication::applicationDirPath() + "/../share/qxray/core/xray/")
#define qxray_DEFAULT_VCORE_PATH (QCoreApplication::applicationDirPath() + "/../share/qxray/core/xray/xray" qxray_EXECUTABLE_SUFFIX)
#elif defined(Q_OS_MACOS) && defined(qxray_BUNDLED_CORES)
#define qxray_HAS_BUNDLED_XRAY
#define qxray_DEFAULT_VASSETS_PATH (QCoreApplication::applicationDirPath() + "/../Resources/core/xray/")
#define qxray_DEFAULT_VCORE_PATH (QCoreApplication::applicationDirPath() + "/../Helpers/xray")
#else
#define qxray_DEFAULT_VASSETS_PATH (qxray_CONFIG_DIR + "vcore/")
#define qxray_DEFAULT_VCORE_PATH (qxray_CONFIG_DIR + "vcore/xray" qxray_EXECUTABLE_SUFFIX)
#endif
#elif defined(qxray_DEFAULT_VCORE_PATH) && defined(qxray_DEFAULT_VASSETS_PATH)
// ---- Using user-specified VCore and VAssets path
#else
#error Both qxray_DEFAULT_VCORE_PATH and qxray_DEFAULT_VASSETS_PATH need to be presented when using manually specify the paths.
#endif

#define QSTRN(num) QString::number(num)

#define OUTBOUND_TAG_BLACKHOLE "BLACKHOLE"
#define OUTBOUND_TAG_DIRECT "DIRECT"
#define OUTBOUND_TAG_PROXY "PROXY"
#define OUTBOUND_TAG_FORWARD_PROXY "qxray_FORWARD_PROXY"

#define API_TAG_DEFAULT "qxray_API"
#define API_TAG_INBOUND "qxray_API_INBOUND"

#define qxray_USE_FPROXY_KEY "_qxray_USE_GLOBAL_FORWARD_PROXY_"
