#include "components/proxy/QvProxyConfigurator.hpp"
#include "ui/widgets/qxrayWidgetApplication.hpp"
#include "ui/widgets/common/WidgetUIBase.hpp"
#include "ui/widgets/styles/PineJadeTheme.hpp"
#include "utils/QvHelpers.hpp"
#include "w_MainWindow.hpp"

#include <QPainter>

#ifdef Q_OS_MAC
#include <ApplicationServices/ApplicationServices.h>
#endif

#define QV_MODULE_NAME "MainWindowExtra"

namespace
{
    constexpr auto TRAY_CONNECTION_ID_PROPERTY = "trayConnectionId";
    constexpr auto TRAY_BASE_TEXT_PROPERTY = "trayBaseText";
}

QIcon MainWindow::TrayStatusDotIcon()
{
    static const QIcon icon = []() {
        QIcon result;
        for (const int size : { 16, 20, 24, 32, 48, 64 })
        {
            QPixmap pixmap(size, size);
            pixmap.fill(Qt::transparent);
            QPainter painter(&pixmap);
            painter.setRenderHint(QPainter::Antialiasing, true);
            painter.setPen(Qt::NoPen);
            painter.setBrush(QColor(0x2f, 0x8f, 0xff));
            const qreal radius = size * 0.25;
            painter.drawEllipse(QPointF(size / 2.0, size / 2.0), radius, radius);
            painter.end();
            result.addPixmap(pixmap);
        }
        return result;
    }();
    return icon;
}

void MainWindow::UpdateTrayStatusIcons()
{
    const auto activeDot = TrayStatusDotIcon();
    tray_action_BypassCN->setIcon(GlobalConfig.defaultRouteConfig.connectionConfig.bypassCN ? activeDot : QIcon());
    tray_action_SystemProxy->setIcon(tray_SystemProxyEnabled ? activeDot : QIcon());
}

void MainWindow::UpdateTrayPresentation()
{
    if (tray_SystemProxyEnabled)
        qvAppTrayIcon->setIcon(Q_TRAYICON("tray-systemproxy"));
    else if (tray_NodeConnected)
        qvAppTrayIcon->setIcon(Q_TRAYICON("tray-connected"));
    else
        qvAppTrayIcon->setIcon(Q_TRAYICON("tray"));
    tray_action_SystemProxy->setEnabled(tray_NodeConnected || tray_SystemProxyEnabled);
    UpdateTrayStatusIcons();
}

void MainWindow::RefreshSystemProxyStateFromSystem()
{
    const auto state = QuerySystemProxyState();
    if (!state.known)
        return;
    tray_SystemProxyEnabled = state.enabled();
    UpdateTrayPresentation();
}

void MainWindow::OnTrayRootMenuReadyToShow()
{
    SyncSystemProxyState(false);
}

void MainWindow::ToggleBypassCN()
{
    GlobalConfig.defaultRouteConfig.connectionConfig.bypassCN = !GlobalConfig.defaultRouteConfig.connectionConfig.bypassCN;
    SaveGlobalSettings();
    UpdateTrayStatusIcons();
    if (!KernelInstance->CurrentConnection().isEmpty())
    {
        qApp->processEvents();
        ConnectionManager->RestartConnection();
    }
}

void MainWindow::ToggleSystemProxy()
{
    RefreshSystemProxyStateFromSystem();
    if (tray_SystemProxyEnabled)
        MWClearSystemProxy();
    else
        MWSetSystemProxy();
}

QString MainWindow::FormatRecentConnectionLatency(const ConnectionId &id) const
{
    // Reuse the labels already translated for the connection list.
    if (tray_TestingConnectionIds.contains(id.toString()))
        return QCoreApplication::translate("ConnectionItemWidget", "Testing...");
    const auto latency = GetConnectionLatency(id);
    if (latency == static_cast<int64_t>(LATENCY_TEST_VALUE_NODATA))
        return QCoreApplication::translate("ConnectionItemWidget", "Not Tested");
    if (latency == static_cast<int64_t>(LATENCY_TEST_VALUE_UNSUPPORTED))
        return QCoreApplication::translate("ConnectionItemWidget", "Unsupported");
    if (latency == static_cast<int64_t>(LATENCY_TEST_VALUE_ERROR))
        return QCoreApplication::translate("ConnectionItemWidget", "Error");
    return QString::number(latency) + " ms";
}

void MainWindow::UpdateRecentConnectionLatency(const ConnectionId &id)
{
    bool found = false;
    for (auto *action : tray_RecentConnectionsMenu->actions())
    {
        if (action->property(TRAY_CONNECTION_ID_PROPERTY).toString() != id.toString())
            continue;
        action->setText(action->property(TRAY_BASE_TEXT_PROPERTY).toString() + "\t" + FormatRecentConnectionLatency(id));
        found = true;
    }
    if (!found)
        return;
    if (tray_RecentConnectionsMenu->isVisible())
        tray_RecentConnectionsMenu->adjustSize();
}

void MainWindow::MWToggleVisibilitySetText()
{
    if (isHidden() || isMinimized())
        tray_action_ToggleVisibility->setText(tr("Show"));
    else
        tray_action_ToggleVisibility->setText(tr("Hide"));
}

void MainWindow::MWToggleVisibility()
{
    if (isHidden() || isMinimized())
        MWShowWindow();
    else
        MWHideWindow();
}

void MainWindow::MWShowWindow()
{
#if qxray_FEATURE(ui_has_store_state)
    const bool wasRestoring = restoringUiState;
    restoringUiState = true;
    RestoreState();
    restoringUiState = wasRestoring;
#endif
    this->show();
#ifdef Q_OS_WIN
    setWindowState(Qt::WindowNoState);
    SetWindowPos(HWND(this->winId()), HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
    QThread::msleep(20);
    SetWindowPos(HWND(this->winId()), HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
#endif
#ifdef Q_OS_MAC
    ProcessSerialNumber psn = { 0, kCurrentProcess };
    TransformProcessType(&psn, kProcessTransformToForegroundApplication);
#endif
    MWToggleVisibilitySetText();
}

void MainWindow::MWHideWindow()
{
#ifdef Q_OS_MAC
    ProcessSerialNumber psn = { 0, kCurrentProcess };
    TransformProcessType(&psn, kProcessTransformToUIElementApplication);
#endif
#if qxray_FEATURE(ui_has_store_state)
    FlushUiStateSave();
#endif
    this->hide();
    MWToggleVisibilitySetText();
}

void MainWindow::MWSetSystemProxy()
{
    ApplySystemProxyEndpoint(ResolveSystemProxyEndpoint(), true, true);
}

MainWindow::SystemProxyEndpoint MainWindow::ResolveSystemProxyEndpoint() const
{
    SystemProxyEndpoint endpoint;
    if (tray_NodeConnected)
    {
        QString httpAddress;
        QString socksAddress;
        for (const auto &info : KernelInstance->GetCurrentConnectionInboundInfo())
        {
            if (info.protocol == "http")
            {
                endpoint.httpPort = info.port;
                httpAddress = info.address;
            }
            else if (info.protocol == "socks")
            {
                endpoint.socksPort = info.port;
                socksAddress = info.address;
            }
        }
        endpoint.address = endpoint.httpPort > 0 ? httpAddress : socksAddress;
    }

    if (endpoint.httpPort <= 0 && endpoint.socksPort <= 0)
    {
        endpoint.address = GlobalConfig.inboundConfig.listenip;
        if (GlobalConfig.inboundConfig.useHTTP)
            endpoint.httpPort = GlobalConfig.inboundConfig.httpSettings.port;
        if (GlobalConfig.inboundConfig.useSocks)
            endpoint.socksPort = GlobalConfig.inboundConfig.socksSettings.port;
    }

    const QHostAddress ha(endpoint.address);
    if (ha.isEqual(QHostAddress::AnyIPv4)) // "0.0.0.0"
        endpoint.address = "127.0.0.1";
    else if (ha.isEqual(QHostAddress::AnyIPv6)) // "::"
        endpoint.address = "::1";
    return endpoint;
}

void MainWindow::ApplySystemProxyEndpoint(const SystemProxyEndpoint &endpoint, bool interactive, bool announce)
{
    if (!endpoint.isValid())
    {
        LOG("Neither of HTTP nor SOCKS is enabled, cannot set system proxy.");
        RefreshSystemProxyStateFromSystem();
        if (interactive)
            QvMessageBoxWarn(this, tr("Cannot set system proxy"), tr("Both HTTP and SOCKS inbounds are not enabled"));
        return;
    }

    LOG("ProxyAddress: " + endpoint.address);
    LOG("HTTP Port: " + QSTRN(endpoint.httpPort));
    LOG("SOCKS Port: " + QSTRN(endpoint.socksPort));
    systemProxyLastAttempt.restart();
    systemProxyLastAttemptKey = endpoint.key();
    const auto result = SetSystemProxy(endpoint.address, endpoint.httpPort, endpoint.socksPort);
    if (!result.success)
    {
        LOG("Failed to set system proxy: " + result.errorMessage);
        RefreshSystemProxyStateFromSystem();
        if (interactive)
        {
            QvMessageBoxWarn(this, tr("Cannot set system proxy"),
                             result.errorMessage.isEmpty() ? tr("Failed to apply system proxy settings.") : result.errorMessage);
        }
        return;
    }
    systemProxyAppliedEndpointKey = endpoint.key();
    systemProxyLastAttempt.invalidate();
    systemProxyLastAttemptKey.clear();
    RefreshSystemProxyStateFromSystem();
    if (announce && !GlobalConfig.uiConfig.quietMode)
    {
        QvWidgetApplication->ShowTrayMessage(tr("System proxy configured."));
    }
}

void MainWindow::SyncSystemProxyState(bool initial)
{
    if (initial)
        systemProxyInitialSyncPending = true;
    const auto state = QuerySystemProxyState();
    if (!state.known)
        return;

    const bool wasEnabled = tray_SystemProxyEnabled;
    tray_SystemProxyEnabled = state.enabled();
    if (!tray_SystemProxyEnabled)
    {
        systemProxyInitialSyncPending = false;
        systemProxyAppliedEndpointKey.clear();
        UpdateTrayPresentation();
        return;
    }

    const auto endpoint = ResolveSystemProxyEndpoint();
    bool shouldApply = false;
    if (systemProxyInitialSyncPending || !wasEnabled)
    {
        shouldApply = true;
    }
    else if (endpoint.isValid())
    {
        if (endpoint.key() != systemProxyAppliedEndpointKey)
        {
            shouldApply = true;
        }
        else if (state.autoConfigEnabled)
        {
            // qxray manages the system proxy as an explicit manual proxy.
            // A PAC configuration left in place means it was changed elsewhere.
            shouldApply = true;
        }
        else if (state.manualEnabled && !state.proxyServer.isEmpty())
        {
            const int port = endpoint.httpPort > 0 ? endpoint.httpPort : endpoint.socksPort;
            const auto expected = FormatWindowsProxyServer(endpoint.address, port);
            if (state.proxyServer.compare(expected, Qt::CaseInsensitive) != 0)
                shouldApply = true;
        }
    }
    systemProxyInitialSyncPending = false;

    if (!shouldApply)
    {
        UpdateTrayPresentation();
        return;
    }

    // Retry the same endpoint at most once every 10 seconds, but do not delay
    // applying a new endpoint (for example after connecting to another node).
    const bool sameFailedTarget = systemProxyLastAttempt.isValid() && systemProxyLastAttemptKey == endpoint.key() &&
                                  systemProxyLastAttempt.elapsed() < 10000;
    if (sameFailedTarget)
        UpdateTrayPresentation();
    else
        ApplySystemProxyEndpoint(endpoint, false, false);
}

void MainWindow::MWClearSystemProxy()
{
    const auto result = ClearSystemProxy();
    if (!result.success)
    {
        LOG("Failed to clear system proxy: " + result.errorMessage);
        RefreshSystemProxyStateFromSystem();
        QvMessageBoxWarn(this, tr("Cannot clear system proxy"),
                         result.errorMessage.isEmpty() ? tr("Failed to remove system proxy settings.") : result.errorMessage);
        return;
    }
    systemProxyAppliedEndpointKey.clear();
    tray_SystemProxyEnabled = false;
    RefreshSystemProxyStateFromSystem();
    if (!GlobalConfig.uiConfig.quietMode)
    {
        QvWidgetApplication->ShowTrayMessage(tr("System proxy removed."));
    }
}

bool MainWindow::StartAutoConnectionEntry()
{
    if (QvCoreApplication->StartupArguments.noAutoConnection)
        return false;
    switch (GlobalConfig.autoStartBehavior)
    {
        case AUTO_CONNECTION_NONE: return false;
        case AUTO_CONNECTION_FIXED: return ConnectionManager->StartConnection(GlobalConfig.autoStartId);
        case AUTO_CONNECTION_LAST_CONNECTED: return ConnectionManager->StartConnection(GlobalConfig.lastConnectedId);
    }
    Q_UNREACHABLE();
}

void MainWindow::CheckSubscriptionsUpdate()
{
    QList<std::pair<QString, GroupId>> updateList;
    QStringList updateNamesList;

    for (const auto &entry : ConnectionManager->Subscriptions())
    {
        const auto info = ConnectionManager->GetGroupMetaObject(entry);
        //
        // The update is ignored.
        if (info.subscriptionOption.updateInterval == 0)
            continue;
        //
        const auto lastRenewDate = QDateTime::fromSecsSinceEpoch(info.lastUpdatedDate);
        const auto renewTime = lastRenewDate.addSecs(info.subscriptionOption.updateInterval * 86400);

        if (renewTime <= QDateTime::currentDateTime())
        {
            updateList << std::pair{ info.displayName, entry };
            updateNamesList << info.displayName;
            LOG(QString("Subscription update \"%1\": L=%2 R=%3 I=%4")
                    .arg(info.displayName)
                    .arg(lastRenewDate.toString())
                    .arg(QSTRN(info.subscriptionOption.updateInterval))
                    .arg(renewTime.toString()));
        }
    }

    if (!updateList.isEmpty())
    {
        const auto result = GlobalConfig.uiConfig.quietMode ? Yes :
                                                              QvMessageBoxAsk(this, tr("Update Subscriptions"),                            //
                                                                              tr("Do you want to update these subscriptions?") + NEWLINE + //
                                                                                  updateNamesList.join(NEWLINE),                           //
                                                                              { Yes, No, Ignore });

        for (const auto &[name, id] : updateList)
        {
            if (result == Yes)
            {
                // Automatic updates must not fetch a plain-HTTP subscription
                // silently: its payload has no integrity protection. The user can
                // still update it explicitly from the context menu after a warning.
                if (IsPlainHttpUrl(ConnectionManager->GetGroupMetaObject(id).subscriptionOption.address))
                {
                    LOG("Skipped automatic update of an insecure HTTP subscription: " + name);
                    continue;
                }
                LOG("Updating subscription: " + name);
                ConnectionManager->UpdateSubscriptionAsync(id);
            }
            else if (result == Ignore)
            {
                LOG("Ignored subscription update: " + name);
                ConnectionManager->IgnoreSubscriptionUpdate(id);
            }
        }
    }
}

void MainWindow::updateColorScheme()
{
    EnsurePineJadeLayout();
    UpdateTrayPresentation();
    //
    if (PineJade::isActive())
    {
        const auto &palette = PineJade::palette(PineJade::isDark());
        // Toolbar actions are text-only so navigation and connection actions share one style.
        importConfigButton->setIcon(QIcon());
        newConnectionBtn->setIcon(QIcon());
        if (filterSearchAction)
            filterSearchAction->setIcon(PineJade::tintedIcon("search", palette.textTertiary));
    }
    else
    {
        importConfigButton->setIcon(QIcon(qxray_COLORSCHEME_FILE("add")));
        newConnectionBtn->setIcon(QIcon());
        if (filterSearchAction)
            filterSearchAction->setIcon(QIcon(qxray_COLORSCHEME_FILE("search")));
    }
    updownImageBox->setStyleSheet("image: url(" + qxray_COLORSCHEME_FILE("netspeed_arrow") + ")");
    updownImageBox_2->setStyleSheet("image: url(" + qxray_COLORSCHEME_FILE("netspeed_arrow") + ")");
    //
    tray_action_ToggleVisibility->setIcon(this->windowIcon());

    action_RCM_Start->setIcon(QIcon(qxray_COLORSCHEME_FILE("start")));
    action_RCM_Edit->setIcon(QIcon(qxray_COLORSCHEME_FILE("edit")));
    action_RCM_EditJson->setIcon(QIcon(qxray_COLORSCHEME_FILE("code")));
    action_RCM_EditComplex->setIcon(QIcon(qxray_COLORSCHEME_FILE("edit")));
    action_RCM_DuplicateConnection->setIcon(QIcon(qxray_COLORSCHEME_FILE("copy")));
    action_RCM_DeleteConnection->setIcon(QIcon(qxray_COLORSCHEME_FILE("ashbin")));
    action_RCM_ResetStats->setIcon(QIcon(qxray_COLORSCHEME_FILE("ashbin")));
    action_RCM_TestLatency->setIcon(QIcon(qxray_COLORSCHEME_FILE("ping_gauge")));
    action_RCM_RealLatencyTest->setIcon(QIcon(qxray_COLORSCHEME_FILE("ping_gauge")));
    //
    clearChartBtn->setIcon(QIcon(qxray_COLORSCHEME_FILE("ashbin")));
    clearlogButton->setIcon(QIcon(qxray_COLORSCHEME_FILE("ashbin")));
    //
    locateBtn->setIcon(QIcon(qxray_COLORSCHEME_FILE("map")));
    sortBtn->setIcon(QIcon(qxray_COLORSCHEME_FILE("arrow-down-filling")));
    filterBtn->setIcon(QIcon(qxray_COLORSCHEME_FILE("filter")));
    UpdateConnectionViewActionIcons();
    UpdateCollapseGroupsButton();
    if (speedChartWidget)
    {
        speedChartWidget->UpdateSpeedPlotSettings();
        speedChartWidget->replot();
    }
    if (vCoreLogHighlighter)
        vCoreLogHighlighter->SetDarkMode(GlobalConfig.uiConfig.useDarkTheme);
    if (modelHelper)
        modelHelper->RefreshGroupAppearances();
}

void MainWindow::UpdateActionTranslations()
{
    tray_RecentConnectionsMenu->setTitle(tr("Recent Connections"));
    tray_ClearRecentConnectionsAction->setText(tr("Clear Recent Connections"));
    //
    tray_action_ToggleVisibility->setText(tr("Hide"));
    tray_action_Preferences->setText(tr("Preferences"));
    tray_action_Quit->setText(tr("Quit"));
    tray_action_Start->setText(tr("Connect"));
    tray_action_Restart->setText(tr("Reconnect"));
    tray_action_Stop->setText(tr("Disconnect"));
    tray_action_BypassCN->setText(tr("Bypass CN Mainland"));
    tray_action_SystemProxy->setText(tr("System Proxy"));
    //
    action_RCM_Start->setText(tr("Connect to this"));
    action_RCM_SetAutoConnection->setText(tr("Set as automatically connected"));
    action_RCM_EditJson->setText(tr("Edit as JSON"));
    action_RCM_UpdateSubscription->setText(tr("Update Subscription"));
    action_RCM_EditComplex->setText(tr("Edit as Complex Config"));
    action_RCM_RenameConnection->setText(tr("Rename"));
    action_RCM_Edit->setText(tr("Edit"));
    action_RCM_DuplicateConnection->setText(tr("Duplicate to the Same Group"));
    action_RCM_TestLatency->setText(tr("Test Latency"));
    action_RCM_RealLatencyTest->setText(tr("Test Real Latency"));
    action_RCM_ResetStats->setText(tr("Clear Usage Data"));
    action_RCM_DeleteConnection->setText(tr("Delete Connection"));
    //
    sortMenu->setTitle(tr("Sort connection list."));
    sortAction_SortByName_Asc->setText(tr("By connection name, A-Z"));
    sortAction_SortByName_Dsc->setText(tr("By connection name, Z-A"));
    sortAction_SortByPing_Asc->setText(tr("By latency, Ascending"));
    sortAction_SortByPing_Dsc->setText(tr("By latency, Descending"));
    sortAction_SortByData_Asc->setText(tr("By data, Ascending"));
    sortAction_SortByData_Dsc->setText(tr("By data, Descending"));
    //
    filterMenu->setTitle(tr("Filter connections"));
    filterAction_ShowAll->setText(tr("All"));
    filterAction_ShowConnected->setText(tr("Connected"));
    filterAction_ShowDisconnected->setText(tr("Disconnected"));
    UpdateConnectionViewActionIcons();
    UpdateCollapseGroupsButton();
    //
    action_RCM_SwitchCoreLog->setText(tr("Switch to Core log"));
    action_RCM_SwitchqxrayLog->setText(tr("Switch to qxray log"));
    //
    action_RCM_CopyGraph->setText(tr("Copy graph as image."));
    action_RCM_CopyRecentLogs->setText(tr("Copy latest logs."));
    action_RCM_CopySelected->setText(tr("Copy selected."));
}
