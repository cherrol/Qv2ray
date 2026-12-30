#pragma once
#include "base/models/ConnectionViewState.hpp"
#include "ui/common/LogHighlighter.hpp"
#include "ui/common/QvMessageBus.hpp"
#include "ui/common/speedchart/speedwidget.hpp"
#include "ui/widgets/common/WidgetUIBase.hpp"
#include "ui/widgets/models/ConnectionModelHelper.hpp"
#include "ui/widgets/widgets/ConnectionInfoWidget.hpp"
#include "ui/widgets/widgets/ConnectionItemWidget.hpp"
#include "ui_w_MainWindow.h"

#include <QHostAddress>
#include <QElapsedTimer>
#include <QMainWindow>
#include <QMenu>
#include <QSet>
#include <QTimer>

namespace qxrayPlugin
{
}

class MainWindow
    : public QMainWindow
    , QvStateObject
    , Ui::MainWindow
{
    Q_OBJECT
  public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;
    void ProcessCommand(QString command, QStringList commands, QMap<QString, QString> args);

  signals:
    void StartConnection() const;
    void StopConnection() const;
    void RestartConnection() const;

  private:
    QvMessageBusSlotDecl;
  private slots:
    void on_activatedTray(QSystemTrayIcon::ActivationReason reason);
    void on_preferencesBtn_clicked();
    void on_clearlogButton_clicked();
    void on_connectionTreeView_customContextMenuRequested(const QPoint &pos);
    void on_importConfigButton_clicked();
    void on_subsButton_clicked();
    //
    void on_locateBtn_clicked();
    //
    void on_chartVisibilityBtn_clicked();
    void on_logVisibilityBtn_clicked();
    void on_clearChartBtn_clicked();
    void on_masterLogBrowser_textChanged();
    //
    void on_pluginsBtn_clicked();
    void on_collapseGroupsBtn_clicked();
    void on_newConnectionBtn_clicked();
    void on_newComplexConnectionBtn_clicked();
    //
    void on_connectionTreeView_doubleClicked(const QModelIndex &index);
    void on_connectionTreeView_clicked(const QModelIndex &index);

  private:
    // Do not declare as slots, we connect them manually.

    struct SystemProxyEndpoint
    {
        QString address;
        int httpPort = 0;
        int socksPort = 0;

        bool isValid() const
        {
            return !address.isEmpty() && ((httpPort > 0 && httpPort < 65536) || (socksPort > 0 && socksPort < 65536));
        }

        QString key() const
        {
            return address + "|" + QString::number(httpPort) + "|" + QString::number(socksPort);
        }
    };

    void Action_Exit();
    void Action_Start();
    void Action_SetAutoConnection();
    void Action_Edit();
    void Action_EditJson();
    void Action_EditComplex();
    void Action_UpdateSubscription();
    void Action_TestLatency();
    void Action_TestRealLatency();
    void Action_RenameConnection();
    void Action_DeleteConnections();
    void Action_DuplicateConnection();
    void Action_ResetStats();
    void Action_CopyGraphAsImage();
    void Action_CopyRecentLogs();

  private:
    void MWToggleVisibilitySetText();
    void MWToggleVisibility();
    void OnEditRequested(const ConnectionId &id);
    void OnEditJsonRequested(const ConnectionId &id);
    void OnConnected(const ConnectionGroupPair &id);
    void OnDisconnected(const ConnectionGroupPair &id);
    //
    void OnStatsAvailable(const ConnectionGroupPair &id, const QMap<StatisticsType, QvStatsSpeedData> &data);
    void OnVCoreLogAvailable(const ConnectionGroupPair &id, const QString &log);
    //
    void SortConnectionList(ConnectionInfoRole byCol, bool asending);
    void SortConnectionList(qxray::base::view_state::ConnectionSortField field, bool ascending);
    void SetConnectionFilterMode(qxray::base::view_state::ConnectionFilterMode mode);
    void OnFilterTextChanged(const QString &text);
    void UpdateConnectionViewActionIcons();
    void UpdateCollapseGroupsButton();
    qxray::base::view_state::ConnectionViewState CaptureViewState() const;
    void RestoreViewState(const QJsonObject &object);
    void ScheduleUiStateSave();
    void FlushUiStateSave();
    void FlushFilterText();
    void FlushPendingLogs();
    void FlushPendingStatsPoint();
    void ResetPendingStats();
    //
    void ReloadRecentConnectionList();
    void OnRecentConnectionsMenuReadyToShow();
    void OnTrayRootMenuReadyToShow();
    //
    void OnLogScrollbarValueChanged(int value);
    //
    void EnsurePineJadeLayout();
    void UpdateActionTranslations();
    static QIcon TrayStatusDotIcon();
    void UpdateTrayStatusIcons();
    void UpdateTrayPresentation();
    void RefreshSystemProxyStateFromSystem();
    SystemProxyEndpoint ResolveSystemProxyEndpoint() const;
    void ApplySystemProxyEndpoint(const SystemProxyEndpoint &endpoint, bool interactive, bool announce);
    void SyncSystemProxyState(bool initial);
    void ToggleBypassCN();
    void ToggleSystemProxy();
    QString FormatRecentConnectionLatency(const ConnectionId &id) const;
    void UpdateRecentConnectionLatency(const ConnectionId &id);

  protected:
    void timerEvent(QTimerEvent *event) override;
    void keyPressEvent(QKeyEvent *e) override;
    void keyReleaseEvent(QKeyEvent *e) override;
    void closeEvent(QCloseEvent *) override;
    void changeEvent(QEvent *e) override;
    void moveEvent(QMoveEvent *e) override;
    void resizeEvent(QResizeEvent *e) override;

  private:
    // Charts
    SpeedWidget *speedChartWidget;
    SyntaxHighlighter *vCoreLogHighlighter;
    ConnectionInfoWidget *infoWidget;
    QAction *filterSearchAction = nullptr;
    //
    // Declare Actions
#define DECL_ACTION(parent, name) QAction *name = new QAction(parent)
    QMenu *tray_RootMenu = new QMenu(this);
    QMenu *tray_RecentConnectionsMenu = new QMenu(this);
    QMenu *sortMenu = new QMenu(this);
    QMenu *filterMenu = new QMenu(this);
    QMenu *logRCM_Menu = new QMenu(this);
    QMenu *connectionListRCM_Menu = new QMenu(this);
    QMenu *graphWidgetMenu = new QMenu(this);
    // Do not set parent=tray_RecentConnectionsMenu
    // Calling clear() will cause this QAction being deleted.
    DECL_ACTION(this, tray_ClearRecentConnectionsAction);
    DECL_ACTION(tray_RootMenu, tray_action_ToggleVisibility);
    DECL_ACTION(tray_RootMenu, tray_action_Preferences);
    DECL_ACTION(tray_RootMenu, tray_action_Quit);
    DECL_ACTION(tray_RootMenu, tray_action_Start);
    DECL_ACTION(tray_RootMenu, tray_action_Restart);
    DECL_ACTION(tray_RootMenu, tray_action_Stop);
    DECL_ACTION(tray_RootMenu, tray_action_BypassCN);
    DECL_ACTION(tray_RootMenu, tray_action_SystemProxy);
    DECL_ACTION(connectionListRCM_Menu, action_RCM_Start);
    DECL_ACTION(connectionListRCM_Menu, action_RCM_SetAutoConnection);
    DECL_ACTION(connectionListRCM_Menu, action_RCM_UpdateSubscription);
    DECL_ACTION(connectionListRCM_Menu, action_RCM_Edit);
    DECL_ACTION(connectionListRCM_Menu, action_RCM_EditJson);
    DECL_ACTION(connectionListRCM_Menu, action_RCM_EditComplex);
    DECL_ACTION(connectionListRCM_Menu, action_RCM_RenameConnection);
    DECL_ACTION(connectionListRCM_Menu, action_RCM_DuplicateConnection);
    DECL_ACTION(connectionListRCM_Menu, action_RCM_TestLatency);
    DECL_ACTION(connectionListRCM_Menu, action_RCM_RealLatencyTest);
    DECL_ACTION(connectionListRCM_Menu, action_RCM_ResetStats);
    DECL_ACTION(connectionListRCM_Menu, action_RCM_DeleteConnection);
    DECL_ACTION(sortMenu, sortAction_SortByName_Asc);
    DECL_ACTION(sortMenu, sortAction_SortByName_Dsc);
    DECL_ACTION(sortMenu, sortAction_SortByPing_Asc);
    DECL_ACTION(sortMenu, sortAction_SortByPing_Dsc);
    DECL_ACTION(sortMenu, sortAction_SortByData_Asc);
    DECL_ACTION(sortMenu, sortAction_SortByData_Dsc);
    DECL_ACTION(filterMenu, filterAction_ShowAll);
    DECL_ACTION(filterMenu, filterAction_ShowConnected);
    DECL_ACTION(filterMenu, filterAction_ShowDisconnected);
    DECL_ACTION(graphWidgetMenu, action_RCM_CopyGraph);
    DECL_ACTION(logRCM_Menu, action_RCM_SwitchCoreLog);
    DECL_ACTION(logRCM_Menu, action_RCM_SwitchqxrayLog);
    DECL_ACTION(logRCM_Menu, action_RCM_CopyRecentLogs);
    DECL_ACTION(logRCM_Menu, action_RCM_CopySelected);
#undef DECL_ACTION

    QTextDocument *vCoreLogDocument = new QTextDocument(this);
    QTextDocument *qvLogDocument = new QTextDocument(this);
    //
    int qvLogTimerId = -1;
    bool qvLogAutoScoll = true;
    // Last known real system proxy state reported by the OS backend.
    bool tray_SystemProxyEnabled = false;
    bool tray_NodeConnected = false;
    bool systemProxyInitialSyncPending = true;
    QString systemProxyAppliedEndpointKey;
    QString systemProxyLastAttemptKey;
    QElapsedTimer systemProxyLastAttempt;
    QSet<QString> tray_TestingConnectionIds;
    qxray::base::view_state::ConnectionSortField currentSortField = qxray::base::view_state::ConnectionSortField::Name;
    bool currentSortAscending = true;
    qxray::base::view_state::ConnectionFilterMode currentFilterMode = qxray::base::view_state::ConnectionFilterMode::All;
    bool restoringUiState = false;
    QTimer *uiStateSaveTimer = nullptr;
    QTimer *filterDebounceTimer = nullptr;
    QTimer *logFlushTimer = nullptr;
    QTimer *statsUpdateTimer = nullptr;
    QTimer *systemProxySyncTimer = nullptr;
    QElapsedTimer statsLastChartUpdate;
    QMap<SpeedWidget::GraphType, long> pendingStatsPoint;
    bool hasPendingStatsPoint = false;
    QString pendingNetSpeedText;
    QString pendingDataAmountText;
    QString pendingTrayTooltip;
    QString pendingVCoreLog;
    QString pendingQvLog;
    //
    ConnectionGroupPair lastConnected;
    void MWSetSystemProxy();
    void MWClearSystemProxy();
    void MWShowWindow();
    void MWHideWindow();
    void CheckSubscriptionsUpdate();
    bool StartAutoConnectionEntry();
    //
    void updateColorScheme();
    //
    qxray::ui::widgets::models::ConnectionListHelper *modelHelper;
};
