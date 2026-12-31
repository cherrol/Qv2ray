#pragma once
#include "base/models/QvConfigIdentifier.hpp"
#include "base/models/QvCoreSettings.hpp"
#include "base/models/QvSafeType.hpp"

#include <chrono>

constexpr int qxray_CONFIG_VERSION = 15;

namespace qxray::base::config
{
    struct QvGraphPenConfig
    {
        int R = 150, G = 150, B = 150;
        float width = 1.5f;
        Qt::PenStyle style = Qt::SolidLine;
        QvGraphPenConfig(){};
        QvGraphPenConfig(int R, int G, int B, float w, Qt::PenStyle s)
        {
            this->R = R;
            this->G = G;
            this->B = B;
            this->width = w;
            this->style = s;
        };
        friend bool operator==(const QvGraphPenConfig &one, const QvGraphPenConfig &another)
        {
            return one.R == another.R && one.G == another.G && one.B == another.B && one.width == another.width && one.style == another.style;
        }
        JSONSTRUCT_REGISTER(QvGraphPenConfig, F(R, G, B, width, style))
    };

    struct qxrayConfig_Graph
    {
        bool useOutboundStats = true;
        bool hasDirectStats = true;
        safetype::QvEnumMap<StatisticsType, safetype::QvPair<QvGraphPenConfig>> colorConfig;
        JSONSTRUCT_COMPARE(qxrayConfig_Graph, useOutboundStats, hasDirectStats, colorConfig)
        JSONSTRUCT_REGISTER(qxrayConfig_Graph, F(useOutboundStats, hasDirectStats, colorConfig))
        const static inline QvPair<QvGraphPenConfig> DefaultPen{ { 134, 196, 63, 1.5f, Qt::SolidLine }, { 50, 153, 255, 1.5f, Qt::SolidLine } };
        const static inline QvPair<QvGraphPenConfig> DirectPen{ { 0, 210, 240, 1.5f, Qt::DotLine }, { 235, 220, 42, 1.5f, Qt::DotLine } };
    };

    struct qxrayConfig_UI
    {
        // "Pine & Jade" is the default look on every platform; both the light
        // and dark built-ins live in StyleManager, custom styles stay selectable.
        QString theme = "Built-in Lightmode";
        QString language = "en_US";
        QList<ConnectionGroupPair> recentConnections;
        qxrayConfig_Graph graphConfig;
        bool quietMode = false;
        bool useDarkTheme = false;
        bool useGlyphTrayIcon = true;
        bool useDarkTrayIcon = false;
        int maximumLogLines = 500;
        int maxJumpListCount = 20;
        bool useOldShareLinkFormat = false;
        bool startMinimized = true;
        bool exitByCloseEvent = false;
        JSONSTRUCT_COMPARE(qxrayConfig_UI, theme, language, quietMode, graphConfig, useDarkTheme, useDarkTrayIcon, useGlyphTrayIcon, maximumLogLines,
                           maxJumpListCount, recentConnections, useOldShareLinkFormat, startMinimized, exitByCloseEvent)
        JSONSTRUCT_REGISTER(qxrayConfig_UI, F(theme, language, quietMode, graphConfig, useDarkTheme, useDarkTrayIcon, useGlyphTrayIcon,
                                               maximumLogLines, maxJumpListCount, recentConnections, useOldShareLinkFormat, startMinimized, exitByCloseEvent))
    };

    struct qxrayConfig_Plugin
    {
        QMap<QString, bool> pluginStates;
        bool v2rayIntegration = true;
        int portAllocationStart = 15000;
        JSONSTRUCT_COMPARE(qxrayConfig_Plugin, pluginStates, v2rayIntegration, portAllocationStart)
        JSONSTRUCT_REGISTER(qxrayConfig_Plugin, F(pluginStates, v2rayIntegration, portAllocationStart))
    };

    struct qxrayConfig_Kernel
    {
        bool enableAPI = true;
        int statsPort = 15490;
        // Xray-core is the default core. V2Ray-core v5 (v2fly) is the only
        // alternative; legacy v4 values are normalized when settings load.
        CoreType coreType = CORE_XRAY;
        //
        QString v2CorePath_linux;
        QString v2AssetsPath_linux;
        QString v2CorePath_macx;
        QString v2AssetsPath_macx;
        QString v2CorePath_win;
        QString v2AssetsPath_win;

#ifdef Q_OS_LINUX
#define _VARNAME_VCOREPATH_ v2CorePath_linux
#define _VARNAME_VASSETSPATH_ v2AssetsPath_linux
#elif defined(Q_OS_MACOS)
#define _VARNAME_VCOREPATH_ v2CorePath_macx
#define _VARNAME_VASSETSPATH_ v2AssetsPath_macx
#elif defined(Q_OS_WIN)
#define _VARNAME_VCOREPATH_ v2CorePath_win
#define _VARNAME_VASSETSPATH_ v2AssetsPath_win
#endif

        inline const QString KernelPath(const QString &path = "")
        {
            return path.isEmpty() ? _VARNAME_VCOREPATH_ : _VARNAME_VCOREPATH_ = path;
        }
        inline const QString AssetsPath(const QString &path = "")
        {
            return path.isEmpty() ? _VARNAME_VASSETSPATH_ : _VARNAME_VASSETSPATH_ = path;
        }

#undef _VARNAME_VCOREPATH_
#undef _VARNAME_VASSETSPATH_

        JSONSTRUCT_COMPARE(qxrayConfig_Kernel, enableAPI, statsPort, //
                           coreType,                                 //
                           v2CorePath_linux, v2AssetsPath_linux,      //
                           v2CorePath_macx, v2AssetsPath_macx,        //
                           v2CorePath_win, v2AssetsPath_win)
        JSONSTRUCT_REGISTER(qxrayConfig_Kernel,                     //
                            F(enableAPI, statsPort),                 //
                            A(coreType),                             //
                            F(v2CorePath_linux, v2AssetsPath_linux), //
                            F(v2CorePath_macx, v2AssetsPath_macx),   //
                            F(v2CorePath_win, v2AssetsPath_win))
    };

    struct qxrayConfig_Update
    {
        enum UpdateChannel
        {
            CHANNEL_STABLE = 0,
            CHANNEL_TESTING = 1
        };
        UpdateChannel updateChannel = CHANNEL_STABLE;
        QString ignoredVersion;
        JSONSTRUCT_COMPARE(qxrayConfig_Update, updateChannel, ignoredVersion)
        JSONSTRUCT_REGISTER(qxrayConfig_Update, F(ignoredVersion, updateChannel))
    };

    struct qxrayConfig_Advanced
    {
        bool testLatencyPeriodically = false;
        bool disableSystemRoot = false;
        bool testLatencyOnConnected = false;
        JSONSTRUCT_COMPARE(qxrayConfig_Advanced, testLatencyPeriodically, disableSystemRoot, testLatencyOnConnected)
        JSONSTRUCT_REGISTER(qxrayConfig_Advanced, F(testLatencyPeriodically, disableSystemRoot, testLatencyOnConnected))
    };

    enum qxrayLatencyTestingMethod
    {
        TCPING = 0,
        ICMPING = 1,
        REALPING = 2
    };

    struct qxrayConfig_Network
    {
        enum qxrayProxyType
        {
            QVPROXY_NONE = 0,
            QVPROXY_SYSTEM = 1,
            QVPROXY_CUSTOM = 2
        };

        qxrayLatencyTestingMethod latencyTestingMethod = REALPING;
        static constexpr char defaultLatencyUrl[] = "https://www.gstatic.com/generate_204";
        QString latencyRealPingTestURL = QString::fromLatin1(defaultLatencyUrl);
        int latencyTestCount = 5;
        int latencyConcurrency = 4;
        int latencyTestTimeoutMs = 8000;
        QString bandwidthDownloadTestURL = "https://speed.cloudflare.com/__down?bytes=104857600";
        QString bandwidthUploadTestURL = "https://speed.cloudflare.com/__up";
        int bandwidthTestDurationSeconds = 8;
        int bandwidthTestTimeoutMs = 30000;
        qxrayProxyType proxyType = QVPROXY_NONE;
        QString address = "127.0.0.1";
        QString type = "http";
        int port = 8000;
        QString userAgent = "qxray/$VERSION WebRequestHelper";
        JSONSTRUCT_COMPARE(qxrayConfig_Network, latencyTestingMethod, latencyRealPingTestURL, latencyTestCount, latencyTestTimeoutMs, latencyConcurrency, bandwidthDownloadTestURL,
                           bandwidthUploadTestURL, bandwidthTestDurationSeconds, bandwidthTestTimeoutMs, proxyType, type, address, port, userAgent)
        JSONSTRUCT_REGISTER(qxrayConfig_Network, F(latencyTestingMethod, latencyRealPingTestURL, latencyTestCount, latencyTestTimeoutMs, latencyConcurrency, bandwidthDownloadTestURL,
                                                   bandwidthUploadTestURL, bandwidthTestDurationSeconds, bandwidthTestTimeoutMs, proxyType, type, address, port, userAgent))
    };

    enum qxrayAutoConnectionBehavior
    {
        AUTO_CONNECTION_NONE = 0,
        AUTO_CONNECTION_FIXED = 1,
        AUTO_CONNECTION_LAST_CONNECTED = 2
    };

    struct qxrayConfigObject
    {
        int config_version;
        int logLevel = 0;
        //
        ConnectionGroupPair autoStartId;
        ConnectionGroupPair lastConnectedId;
        qxrayAutoConnectionBehavior autoStartBehavior = AUTO_CONNECTION_NONE;
        //
        qxrayConfig_UI uiConfig;
        qxrayConfig_Plugin pluginConfig;
        qxrayConfig_Kernel kernelConfig;
        qxrayConfig_Update updateConfig;
        qxrayConfig_Network networkConfig;
        QvConfig_Inbounds inboundConfig;
        QvConfig_Outbounds outboundConfig;
        qxrayConfig_Advanced advancedConfig;
        GroupRoutingConfig defaultRouteConfig;

        explicit qxrayConfigObject()
        {
            config_version = qxray_CONFIG_VERSION;
        }
#if QT_VERSION < QT_VERSION_CHECK(5, 13, 0)
        Q_DISABLE_COPY(qxrayConfigObject);
#else
        Q_DISABLE_COPY_MOVE(qxrayConfigObject);
#endif
        JSONSTRUCT_COMPARE(qxrayConfigObject, config_version, logLevel, autoStartId, lastConnectedId, autoStartBehavior, uiConfig, pluginConfig,
                           kernelConfig, updateConfig, networkConfig, inboundConfig, outboundConfig, advancedConfig, defaultRouteConfig)
        JSONSTRUCT_REGISTER_NOCOPYMOVE(qxrayConfigObject,                                                                   //
                                       A(config_version, autoStartId, lastConnectedId, autoStartBehavior, logLevel),         //
                                       A(uiConfig, advancedConfig, pluginConfig, updateConfig, kernelConfig, networkConfig), //
                                       A(inboundConfig, outboundConfig, defaultRouteConfig))
    };
} // namespace qxray::base::config
