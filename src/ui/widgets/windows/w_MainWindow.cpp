#include "w_MainWindow.hpp"

#include "components/proxy/QvProxyConfigurator.hpp"
#include "components/update/UpdateChecker.hpp"
#include "core/handler/ConfigHandler.hpp"
#include "core/settings/SettingsBackend.hpp"
#include "plugin-interface/QvGUIPluginInterface.hpp"
#include "ui/widgets/qxrayWidgetApplication.hpp"
#include "ui/widgets/common/LatencyDisplay.hpp"
#include "ui/widgets/common/WidgetUIBase.hpp"
#include "ui/widgets/editors/w_JsonEditor.hpp"
#include "ui/widgets/editors/w_OutboundEditor.hpp"
#include "ui/widgets/editors/w_RoutesEditor.hpp"
#include "ui/widgets/styles/PineJadeTheme.hpp"
#include "ui/widgets/widgets/ConnectionInfoWidget.hpp"
#include "ui/widgets/windows/w_GroupManager.hpp"
#include "ui/widgets/windows/w_ImportConfig.hpp"
#include "ui/widgets/windows/w_PluginManager.hpp"
#include "ui/widgets/windows/w_PreferencesWindow.hpp"
#include "utils/QvHelpers.hpp"

#include <QActionGroup>
#include <QClipboard>
#include <QFrame>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QKeySequence>
#include <QMoveEvent>
#include <QPixmap>
#include <QResizeEvent>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QTextBlock>
#include <QTextCursor>

#define QV_MODULE_NAME "MainWindow"
#define TRAY_TOOLTIP_PREFIX "qxray " qxray_VERSION_STRING
constexpr int TRAY_RECENT_NAME_MAX_WIDTH = 280;
constexpr int UI_STATE_SAVE_DELAY_MS = 350;
constexpr int FILTER_DEBOUNCE_MS = 150;
constexpr int LOG_FLUSH_DELAY_MS = 100;
constexpr int STATS_UI_MIN_INTERVAL_MS = 500;

namespace
{
    using qxray::base::view_state::ConnectionFilterMode;
    using qxray::base::view_state::ConnectionSortField;

    ConnectionInfoRole SortFieldToRole(ConnectionSortField field)
    {
        switch (field)
        {
            case ConnectionSortField::Latency: return ROLE_LATENCY;
            case ConnectionSortField::Quality: return ROLE_QUALITY;
            case ConnectionSortField::Data: return ROLE_DATA_USAGE;
            case ConnectionSortField::Name: break;
        }
        return ROLE_DISPLAYNAME;
    }

    ConnectionSortField RoleToSortField(ConnectionInfoRole role)
    {
        switch (role)
        {
            case ROLE_LATENCY: return ConnectionSortField::Latency;
            case ROLE_QUALITY: return ConnectionSortField::Quality;
            case ROLE_DATA_USAGE: return ConnectionSortField::Data;
            default: break;
        }
        return ConnectionSortField::Name;
    }

    void TrimLogDocument(QTextDocument *document)
    {
        if (!document)
            return;
        const int maxLines = qMax(1, GlobalConfig.uiConfig.maximumLogLines);
        const int excess = document->blockCount() - maxLines;
        if (excess <= 0)
            return;
        const QTextBlock firstKept = document->findBlockByNumber(excess);
        if (!firstKept.isValid())
            return;
        QTextCursor cursor(document);
        cursor.beginEditBlock();
        cursor.setPosition(0);
        cursor.setPosition(firstKept.position(), QTextCursor::KeepAnchor);
        cursor.removeSelectedText();
        cursor.endEditBlock();
    }
} // namespace

#define NumericString(i) (QString("%1").arg(i, 30, 10, QLatin1Char('0')))


QvMessageBusSlotImpl(MainWindow)
{
    switch (msg)
    {
        MBShowDefaultImpl;
        MBHideDefaultImpl;
        MBUpdateColorSchemeDefaultImpl;
        case RETRANSLATE:
        {
            retranslateUi(this);
            UpdateActionTranslations();
            break;
        }
    }
}

void MainWindow::SortConnectionList(ConnectionInfoRole byCol, bool asending)
{
    SortConnectionList(RoleToSortField(byCol), asending);
}

void MainWindow::SortConnectionList(ConnectionSortField field, bool ascending)
{
    currentSortField = field;
    currentSortAscending = ascending;
    modelHelper->Sort(SortFieldToRole(field), ascending ? Qt::AscendingOrder : Qt::DescendingOrder);
    UpdateConnectionViewActionIcons();
    if (!restoringUiState)
        ScheduleUiStateSave();
    on_locateBtn_clicked();
}

void MainWindow::SetConnectionFilterMode(ConnectionFilterMode mode)
{
    currentFilterMode = mode;
    modelHelper->SetFilterMode(mode);
    UpdateConnectionViewActionIcons();
    if (!restoringUiState)
        ScheduleUiStateSave();
}

void MainWindow::OnFilterTextChanged(const QString &text)
{
    if (!modelHelper)
        return;
    if (restoringUiState)
    {
        if (filterDebounceTimer)
            filterDebounceTimer->stop();
        modelHelper->Filter(text);
        return;
    }
    if (!filterDebounceTimer || text.isEmpty())
    {
        if (filterDebounceTimer)
            filterDebounceTimer->stop();
        modelHelper->Filter(text);
    }
    else
    {
        filterDebounceTimer->start();
    }
    ScheduleUiStateSave();
}

void MainWindow::FlushFilterText()
{
    if (filterDebounceTimer)
        filterDebounceTimer->stop();
    if (!modelHelper)
        return;
    modelHelper->Filter(connectionFilterTxt ? connectionFilterTxt->text() : QString());
    if (!restoringUiState)
        ScheduleUiStateSave();
}

void MainWindow::UpdateConnectionViewActionIcons()
{
    const auto activeDot = TrayStatusDotIcon();
    const auto updateSortIcon = [this, &activeDot](QAction *action, ConnectionSortField field, bool ascending) {
        action->setIcon(currentSortField == field && currentSortAscending == ascending ? activeDot : QIcon());
    };
    updateSortIcon(sortAction_SortByName_Asc, ConnectionSortField::Name, true);
    updateSortIcon(sortAction_SortByName_Dsc, ConnectionSortField::Name, false);
    updateSortIcon(sortAction_SortByData_Asc, ConnectionSortField::Data, true);
    updateSortIcon(sortAction_SortByData_Dsc, ConnectionSortField::Data, false);
    updateSortIcon(sortAction_SortByPing_Asc, ConnectionSortField::Latency, true);
    updateSortIcon(sortAction_SortByPing_Dsc, ConnectionSortField::Latency, false);
    updateSortIcon(sortAction_SortByQuality_Dsc, ConnectionSortField::Quality, false);
    updateSortIcon(sortAction_SortByQuality_Asc, ConnectionSortField::Quality, true);

    const auto updateFilterIcon = [this, &activeDot](QAction *action, ConnectionFilterMode mode) {
        action->setIcon(currentFilterMode == mode ? activeDot : QIcon());
    };
    updateFilterIcon(filterAction_ShowAll, ConnectionFilterMode::All);
    updateFilterIcon(filterAction_ShowConnected, ConnectionFilterMode::Connected);
    updateFilterIcon(filterAction_ShowDisconnected, ConnectionFilterMode::Disconnected);
    updateFilterIcon(filterAction_ShowAvailable, ConnectionFilterMode::Available);
    switch (currentFilterMode)
    {
        case ConnectionFilterMode::Connected: filterBtn->setToolTip(tr("Filter: Connected")); break;
        case ConnectionFilterMode::Disconnected: filterBtn->setToolTip(tr("Filter: Disconnected")); break;
        case ConnectionFilterMode::Available: filterBtn->setToolTip(tr("Filter: Available")); break;
        case ConnectionFilterMode::All: filterBtn->setToolTip(tr("Filter: All")); break;
    }
}

void MainWindow::UpdateCollapseGroupsButton()
{
    const bool hasExpandedGroups = modelHelper && modelHelper->HasExpandedGroups();
    const QString iconName = hasExpandedGroups ? "arrow-up" : "arrow-down";
    collapseGroupsBtn->setIcon(QIcon(qxray_COLORSCHEME_FILE(iconName)));
    collapseGroupsBtn->setToolTip(hasExpandedGroups ? tr("Collapse all groups") : tr("Expand all groups"));
}

qxray::base::view_state::ConnectionViewState MainWindow::CaptureViewState() const
{
    qxray::base::view_state::ConnectionViewState state;
    state.searchText = connectionFilterTxt->text();
    state.sortField = currentSortField;
    state.sortAscending = currentSortAscending;
    state.filterMode = currentFilterMode;
    if (modelHelper)
        state.collapsedGroups = modelHelper->CollapsedGroupIds();
    const auto sizes = splitter->sizes();
    if (sizes.size() == 2)
        state.splitterSizes = { sizes.at(0), sizes.at(1) };
    state.chartVisible = !speedChartHolderWidget->isHidden();
    state.logVisible = !masterLogBrowser->isHidden();
    return state;
}

void MainWindow::RestoreViewState(const QJsonObject &object)
{
    if (!modelHelper)
        return;
    if (uiStateSaveTimer)
        uiStateSaveTimer->stop();
    if (filterDebounceTimer)
        filterDebounceTimer->stop();
    const bool wasRestoring = restoringUiState;
    restoringUiState = true;
    const auto state = qxray::base::view_state::ConnectionViewStateFromJson(object);
    {
        const QSignalBlocker blocker(connectionFilterTxt);
        connectionFilterTxt->setText(state.searchText);
    }
    currentSortField = state.sortField;
    currentSortAscending = state.sortAscending;
    currentFilterMode = state.filterMode;
    modelHelper->ApplyViewState(state.filterMode, state.collapsedGroups, SortFieldToRole(state.sortField),
                                state.sortAscending ? Qt::AscendingOrder : Qt::DescendingOrder, state.searchText);
    if (state.splitterSizes.size() == 2)
        splitter->setSizes(state.splitterSizes);
    speedChartHolderWidget->setVisible(state.chartVisible);
    masterLogBrowser->setVisible(state.logVisible);
    UpdateConnectionViewActionIcons();
    UpdateCollapseGroupsButton();
    restoringUiState = wasRestoring;
}

void MainWindow::ScheduleUiStateSave()
{
#if qxray_FEATURE(ui_has_store_state)
    if (restoringUiState || !uiStateSaveTimer)
        return;
    uiStateSaveTimer->start();
#endif
}

void MainWindow::FlushUiStateSave()
{
#if qxray_FEATURE(ui_has_store_state)
    if (uiStateSaveTimer)
        uiStateSaveTimer->stop();
    if (restoringUiState)
        return;
    SaveState();
    if (auto *widgetApplication = qobject_cast<qxrayWidgetApplication *>(qApp))
        widgetApplication->PersistUIStates();
#endif
}

void MainWindow::ReloadRecentConnectionList()
{
    QList<ConnectionGroupPair> newRecentConnections;
    const auto iterateRange = std::min(GlobalConfig.uiConfig.maxJumpListCount, (int) GlobalConfig.uiConfig.recentConnections.count());
    for (auto i = 0; i < iterateRange; i++)
    {
        const auto &item = GlobalConfig.uiConfig.recentConnections.at(i);
        if (newRecentConnections.contains(item) || item.isEmpty())
            continue;
        newRecentConnections << item;
    }
    GlobalConfig.uiConfig.recentConnections = newRecentConnections;
}

void MainWindow::OnRecentConnectionsMenuReadyToShow()
{
    tray_RecentConnectionsMenu->clear();
    tray_RecentConnectionsMenu->addAction(tray_ClearRecentConnectionsAction);
    tray_RecentConnectionsMenu->addSeparator();
    for (const auto &conn : GlobalConfig.uiConfig.recentConnections)
    {
        if (ConnectionManager->IsValidId(conn))
        {
            const auto name = GetDisplayName(conn.connectionId) + " (" + GetDisplayName(conn.groupId) + ")";
            const auto elidedName = tray_RecentConnectionsMenu->fontMetrics().elidedText(name, Qt::ElideRight, TRAY_RECENT_NAME_MAX_WIDTH);
            auto action = tray_RecentConnectionsMenu->addAction(elidedName + "\t" + FormatRecentConnectionLatency(conn.connectionId));
            action->setProperty("trayConnectionId", conn.connectionId.toString());
            action->setProperty("trayBaseText", elidedName);
            if (ConnectionManager->IsConnected(conn))
                action->setIcon(TrayStatusDotIcon());
            connect(action, &QAction::triggered, this, [=]() { emit ConnectionManager->StartConnection(conn); });
        }
    }
}

void MainWindow::EnsurePineJadeLayout()
{
    auto *rootWidget = QMainWindow::centralWidget();
    if (!PineJade::isActive() || rootWidget->property("pineJadeLayout").toBool())
        return;
    rootWidget->setProperty("pineJadeLayout", true);

    // The original .ui keeps every control in one flat grid. For the Pine & Jade
    // themes we arrange the same widgets into a top bar, a scrollable card
    // workspace and a footer, without changing any of their signals or slots.
    verticalLayout_2->setContentsMargins(0, 0, 0, 0);
    verticalLayout_2->setSpacing(0);

    // ── Top bar: navigation and connection actions share one left-aligned toolbar ──
    verticalLayout_2->removeItem(topButtonsLayout);
    delete topButtonsLayout;
    auto *topBar = new QFrame(rootWidget);
    topBar->setObjectName("topBar");
    topBar->setFixedHeight(64);
    auto *topRow = new QHBoxLayout(topBar);
    topRow->setContentsMargins(24, 0, 22, 0);
    topRow->setSpacing(6);
    for (auto *button : { subsButton, pluginsBtn, preferencesBtn })
    {
        button->setCursor(Qt::PointingHandCursor);
        button->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
        topRow->addWidget(button, 0, Qt::AlignVCenter);
    }
    auto *toolbarDivider = new QFrame(topBar);
    toolbarDivider->setObjectName("toolbarDivider");
    toolbarDivider->setFixedSize(1, 22);
    topRow->addWidget(toolbarDivider, 0, Qt::AlignVCenter);
    verticalLayout->removeItem(horizontalLayout_3);
    delete horizontalLayout_3;
    for (auto *button : { importConfigButton, newConnectionBtn, newComplexConnectionBtn })
    {
        button->setCursor(Qt::PointingHandCursor);
        button->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
        topRow->addWidget(button, 0, Qt::AlignVCenter);
    }
    topRow->addStretch(1);
    verticalLayout_2->insertWidget(0, topBar);

    // ── Sidebar rhythm and search field ──
    verticalLayout->setContentsMargins(24, 20, 20, 18);
    verticalLayout->setSpacing(12);
    horizontalLayout_6->setSpacing(8);
    connectionFilterTxt->setClearButtonEnabled(true);
    filterSearchAction = connectionFilterTxt->addAction(QIcon(), QLineEdit::LeadingPosition);
    filterSearchAction->setShortcut(QKeySequence::Find);
    addAction(filterSearchAction);
    connect(filterSearchAction, &QAction::triggered, this, [this] {
        connectionFilterTxt->setFocus(Qt::ShortcutFocusReason);
        connectionFilterTxt->selectAll();
    });
    connectionFilterTxt->setMinimumWidth(80);
    // Start with the caret in search so no toolbar button looks pre-selected on launch.
    connectionFilterTxt->setFocus(Qt::OtherFocusReason);
    for (auto *button : { locateBtn, collapseGroupsBtn, filterBtn, sortBtn })
        button->setCursor(Qt::PointingHandCursor);
    connectionTreeView->setRootIsDecorated(false);
    connectionTreeView->setIndentation(0);
    connectionTreeView->setUniformRowHeights(false);
    connectionTreeView->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    connectionTreeView->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    // ── Right workspace: three aligned cards on the mist canvas ──
    scrollArea->setMinimumWidth(0);
    scrollArea->setFrameShape(QFrame::NoFrame);
    scrollArea->setWidgetResizable(true);
    scrollArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scrollArea->viewport()->setAutoFillBackground(false);
    scrollAreaWidgetContents->setAutoFillBackground(false);
    scrollAreaWidgetContents->setMinimumWidth(0);
    scrollAreaWidgetContents->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    verticalLayout_4->setContentsMargins(24, 24, 24, 24);
    verticalLayout_4->setSpacing(16);
    connectionInfoFrame->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
    connectionInfoFrame->setMinimumHeight(0);
    connectionInfoLayout->setContentsMargins(0, 0, 0, 0);
    connectionInfoLayout->setSpacing(0);

    verticalLayout_4->removeItem(verticalLayout_3);
    delete verticalLayout_3;

    auto *chartCard = new QFrame(scrollAreaWidgetContents);
    chartCard->setObjectName("chartCard");
    chartCard->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    auto *chartLayout = new QVBoxLayout(chartCard);
    chartLayout->setContentsMargins(24, 18, 24, 22);
    chartLayout->setSpacing(12);
    auto *chartHeader = new QHBoxLayout();
    chartHeader->setContentsMargins(0, 0, 0, 0);
    chartHeader->setSpacing(6);
    chartHeader->addWidget(chartVisibilityBtn);
    chartHeader->addStretch(1);
    chartHeader->addWidget(clearChartBtn);
    chartVisibilityBtn->setText(chartVisibilityBtn->text().trimmed());
    chartVisibilityBtn->setCursor(Qt::PointingHandCursor);
    clearChartBtn->setCursor(Qt::PointingHandCursor);
    chartLayout->addLayout(chartHeader);
    chartLayout->addWidget(speedChartHolderWidget, 1);
    speedChartHolderWidget->setMinimumHeight(180);
    speedChartHolderWidget->setAttribute(Qt::WA_StyledBackground, true);
    verticalLayout_4->addWidget(chartCard);
    verticalLayout_4->setStretch(verticalLayout_4->indexOf(chartCard), 1);

    auto *logCard = new QFrame(scrollAreaWidgetContents);
    logCard->setObjectName("logCard");
    logCard->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    auto *logLayout = new QVBoxLayout(logCard);
    logLayout->setContentsMargins(24, 18, 24, 22);
    logLayout->setSpacing(12);
    auto *logHeader = new QHBoxLayout();
    logHeader->setContentsMargins(0, 0, 0, 0);
    logHeader->setSpacing(6);
    logHeader->addWidget(logVisibilityBtn);
    logHeader->addStretch(1);
    auto *liveBadge = new QLabel(QStringLiteral("●  ") + tr("Live"), logCard);
    liveBadge->setObjectName("logLiveBadge");
    logHeader->addWidget(liveBadge);
    logHeader->addSpacing(6);
    logHeader->addWidget(clearlogButton);
    logVisibilityBtn->setText(logVisibilityBtn->text().trimmed());
    logVisibilityBtn->setCursor(Qt::PointingHandCursor);
    clearlogButton->setCursor(Qt::PointingHandCursor);
    logLayout->addLayout(logHeader);
    logLayout->addWidget(masterLogBrowser, 1);
    masterLogBrowser->setMinimumHeight(180);
    masterLogBrowser->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    verticalLayout_4->addWidget(logCard);
    verticalLayout_4->setStretch(verticalLayout_4->indexOf(logCard), 1);
    verticalLayout_4->setStretch(0, 0);

    // ── Footer: keep the live status and both readings, grouped like a card ──
    verticalLayout_2->removeItem(horizontalLayout_2);
    delete horizontalLayout_2;
    auto *footerBar = new QFrame(rootWidget);
    footerBar->setObjectName("footerBar");
    footerBar->setFixedHeight(48);
    auto *footerRow = new QHBoxLayout(footerBar);
    footerRow->setContentsMargins(24, 0, 24, 0);
    footerRow->setSpacing(6);
    connetionStatusLabel->setObjectName("connectionStatusLabel");
    connetionStatusLabel->setMinimumWidth(0);
    connetionStatusLabel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    connetionStatusLabel->setTextFormat(Qt::PlainText);
    label_5->setObjectName("footerSpeedLabel");
    label_6->setObjectName("footerDataLabel");
    netspeedLabel->setMinimumWidth(82);
    dataamountLabel->setMinimumWidth(82);
    footerRow->addWidget(connetionStatusLabel);
    footerRow->addStretch(1);
    footerRow->addWidget(label_5);
    footerRow->addWidget(updownImageBox);
    footerRow->addWidget(netspeedLabel);
    footerRow->addSpacing(18);
    footerRow->addWidget(label_6);
    footerRow->addWidget(updownImageBox_2);
    footerRow->addWidget(dataamountLabel);
    verticalLayout_2->addWidget(footerBar);
    verticalLayout_2->setStretch(0, 0);
    verticalLayout_2->setStretch(1, 1);
    verticalLayout_2->setStretch(2, 0);
}

MainWindow::MainWindow(QWidget *parent) : QMainWindow(parent), QvStateObject("MainWindow")
{
    setupUi(this);
    EnsurePineJadeLayout();
    uiStateSaveTimer = new QTimer(this);
    uiStateSaveTimer->setSingleShot(true);
    uiStateSaveTimer->setInterval(UI_STATE_SAVE_DELAY_MS);
    connect(uiStateSaveTimer, &QTimer::timeout, this, &MainWindow::FlushUiStateSave);
    filterDebounceTimer = new QTimer(this);
    filterDebounceTimer->setSingleShot(true);
    filterDebounceTimer->setInterval(FILTER_DEBOUNCE_MS);
    connect(filterDebounceTimer, &QTimer::timeout, this, &MainWindow::FlushFilterText);
    logFlushTimer = new QTimer(this);
    logFlushTimer->setSingleShot(true);
    logFlushTimer->setInterval(LOG_FLUSH_DELAY_MS);
    connect(logFlushTimer, &QTimer::timeout, this, &MainWindow::FlushPendingLogs);
    statsUpdateTimer = new QTimer(this);
    statsUpdateTimer->setSingleShot(true);
    statsUpdateTimer->setInterval(STATS_UI_MIN_INTERVAL_MS);
    connect(statsUpdateTimer, &QTimer::timeout, this, &MainWindow::FlushPendingStatsPoint);

    addStateOptions("width", { [&] { return width(); }, [&](QJsonValue val) { resize(val.toInt(), size().height()); } });
    addStateOptions("height", { [&] { return height(); }, [&](QJsonValue val) { resize(size().width(), val.toInt()); } });
    addStateOptions("x", { [&] { return x(); }, [&](QJsonValue val) { move(val.toInt(), y()); } });
    addStateOptions("y", { [&] { return y(); }, [&](QJsonValue val) { move(x(), val.toInt()); } });
    addStateOptions("viewState", { [this] { return qxray::base::view_state::ConnectionViewStateToJson(CaptureViewState()); },
                                   [this](QJsonValue val) { RestoreViewState(val.toObject()); } });

    constexpr auto sizeRatioA = 0.382;
    constexpr auto sizeRatioB = 1 - sizeRatioA;
    splitter->setSizes({ (int) (width() * sizeRatioA), (int) (width() * sizeRatioB) });

    QvMessageBusConnect(MainWindow);
    //
    infoWidget = new ConnectionInfoWidget(this);
    connectionInfoLayout->addWidget(infoWidget);
    //
    masterLogBrowser->setDocument(vCoreLogDocument);
    vCoreLogHighlighter = new SyntaxHighlighter(GlobalConfig.uiConfig.useDarkTheme, masterLogBrowser->document());
    // For charts
    speedChartWidget = new SpeedWidget(this);
    speedChart->addWidget(speedChartWidget);
    //
    modelHelper = new ConnectionListHelper(connectionTreeView);
    connect(modelHelper, &ConnectionListHelper::GroupStateChanged, this, [this] {
        UpdateCollapseGroupsButton();
        if (!restoringUiState)
            ScheduleUiStateSave();
    });
    connect(connectionFilterTxt, &QLineEdit::textChanged, this, &MainWindow::OnFilterTextChanged);
    connect(connectionFilterTxt, &QLineEdit::returnPressed, this, &MainWindow::FlushFilterText);
    connect(splitter, &QSplitter::splitterMoved, this, [this](int, int) {
        if (!restoringUiState)
            ScheduleUiStateSave();
    });
    //
    this->setWindowIcon(QIcon(":/assets/icons/qxray.png"));
    updateColorScheme();
    UpdateActionTranslations();
    //
    //
    connect(ConnectionManager, &QvConfigHandler::OnKernelCrashed, [this](const ConnectionGroupPair &, const QString &reason) {
        MWShowWindow();
        QvMessageBoxWarn(this, tr("Kernel terminated."),
                         tr("The kernel terminated unexpectedly:") + NEWLINE + reason + NEWLINE + NEWLINE +
                             tr("To solve the problem, read the kernel log in the log text browser."));
    });
    //
    connect(ConnectionManager, &QvConfigHandler::OnConnected, this, &MainWindow::OnConnected);
    connect(ConnectionManager, &QvConfigHandler::OnDisconnected, this, &MainWindow::OnDisconnected);
    connect(ConnectionManager, &QvConfigHandler::OnStatsAvailable, this, &MainWindow::OnStatsAvailable);
    connect(ConnectionManager, &QvConfigHandler::OnKernelLogAvailable, this, &MainWindow::OnVCoreLogAvailable);
    connect(ConnectionManager, &QvConfigHandler::OnLatencyTestStarted, this, &MainWindow::UpdateRecentConnectionLatency);
    connect(ConnectionManager, &QvConfigHandler::OnLatencyTestFinished, this, &MainWindow::UpdateRecentConnectionLatency);
    //
    connect(ConnectionManager, &QvConfigHandler::OnSubscriptionAsyncUpdateFinished, this,
            [](const GroupId &gid, QvConfigHandler::SubscriptionOutcome outcome) {
        using Outcome = QvConfigHandler::SubscriptionOutcome;
        if (!ConnectionManager->IsValidId(gid) || outcome == Outcome::Cancelled)
            return;
        const auto name = GetDisplayName(gid);
        if (outcome == Outcome::Updated)
            QvWidgetApplication->ShowTrayMessage(tr("Subscription \"%1\" has been updated").arg(name));
        else if (outcome == Outcome::Partial)
            QvWidgetApplication->ShowTrayMessage(tr("Subscription \"%1\" updated partially. Unmatched profiles were kept.").arg(name));
        else
            QvWidgetApplication->ShowTrayMessage(tr("Subscription \"%1\" could not be updated. Existing profiles were kept.").arg(name));
    });
    //
    connect(infoWidget, &ConnectionInfoWidget::OnEditRequested, this, &MainWindow::OnEditRequested);
    connect(infoWidget, &ConnectionInfoWidget::OnJsonEditRequested, this, &MainWindow::OnEditJsonRequested);
    //
    connect(masterLogBrowser->verticalScrollBar(), &QSlider::valueChanged, this, &MainWindow::OnLogScrollbarValueChanged);
    //
    // Setup System tray icons and menus
    qvAppTrayIcon->setToolTip(TRAY_TOOLTIP_PREFIX);
    qvAppTrayIcon->show();
    //
    // Basic tray actions
    tray_action_Start->setEnabled(true);
    tray_action_Stop->setEnabled(false);
    tray_action_Restart->setEnabled(false);
    //
    tray_action_BypassCN->setEnabled(true);
    tray_action_SystemProxy->setEnabled(false);
    //
    tray_RootMenu->addAction(tray_action_ToggleVisibility);
    tray_RootMenu->addSeparator();
    tray_RootMenu->addAction(tray_action_Preferences);
    tray_RootMenu->addAction(tray_action_BypassCN);
    tray_RootMenu->addAction(tray_action_SystemProxy);
    connect(tray_RootMenu, &QMenu::aboutToShow, this, &MainWindow::OnTrayRootMenuReadyToShow);
    //
    tray_RootMenu->addSeparator();
    tray_RootMenu->addMenu(tray_RecentConnectionsMenu);
    connect(tray_RecentConnectionsMenu, &QMenu::aboutToShow, this, &MainWindow::OnRecentConnectionsMenuReadyToShow);
    //
    tray_RootMenu->addSeparator();
    tray_RootMenu->addAction(tray_action_Start);
    tray_RootMenu->addAction(tray_action_Stop);
    tray_RootMenu->addAction(tray_action_Restart);
    tray_RootMenu->addSeparator();
    tray_RootMenu->addAction(tray_action_Quit);
    qvAppTrayIcon->setContextMenu(tray_RootMenu);
    //
    connect(tray_action_ToggleVisibility, &QAction::triggered, this, &MainWindow::MWToggleVisibility);
    connect(tray_action_Preferences, &QAction::triggered, this, &MainWindow::on_preferencesBtn_clicked);
    connect(tray_action_Start, &QAction::triggered, [this] { ConnectionManager->StartConnection(lastConnected); });
    connect(tray_action_Stop, &QAction::triggered, ConnectionManager, &QvConfigHandler::StopConnection);
    connect(tray_action_Restart, &QAction::triggered, ConnectionManager, &QvConfigHandler::RestartConnection);
    connect(tray_action_Quit, &QAction::triggered, this, &MainWindow::Action_Exit);
    connect(tray_action_BypassCN, &QAction::triggered, this, &MainWindow::ToggleBypassCN);
    connect(tray_action_SystemProxy, &QAction::triggered, this, &MainWindow::ToggleSystemProxy);
    UpdateTrayStatusIcons();
    connect(tray_ClearRecentConnectionsAction, &QAction::triggered, [this]() {
        GlobalConfig.uiConfig.recentConnections.clear();
        ReloadRecentConnectionList();
        if (!GlobalConfig.uiConfig.quietMode)
            QvWidgetApplication->ShowTrayMessage(tr("Recent Connection list cleared."));
    });
    connect(qvAppTrayIcon, &QSystemTrayIcon::activated, this, &MainWindow::on_activatedTray);
    //
    // Actions for right click the log text browser
    //
    logRCM_Menu->addAction(action_RCM_CopySelected);
    logRCM_Menu->addAction(action_RCM_CopyRecentLogs);
    logRCM_Menu->addSeparator();
    logRCM_Menu->addAction(action_RCM_SwitchCoreLog);
    logRCM_Menu->addAction(action_RCM_SwitchqxrayLog);
    connect(masterLogBrowser, &QTextBrowser::customContextMenuRequested, [this](const QPoint &) { logRCM_Menu->popup(QCursor::pos()); });
    connect(action_RCM_SwitchCoreLog, &QAction::triggered, [this] { masterLogBrowser->setDocument(vCoreLogDocument); });
    connect(action_RCM_SwitchqxrayLog, &QAction::triggered, [this] { masterLogBrowser->setDocument(qvLogDocument); });
    connect(action_RCM_CopyRecentLogs, &QAction::triggered, this, &MainWindow::Action_CopyRecentLogs);
    connect(action_RCM_CopySelected, &QAction::triggered, masterLogBrowser, &QTextBrowser::copy);
    //
    speedChartWidget->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(speedChartWidget, &QWidget::customContextMenuRequested, [this](const QPoint &) { graphWidgetMenu->popup(QCursor::pos()); });
    //
    masterLogBrowser->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    {
        auto font = masterLogBrowser->font();
        font.setPointSize(9);
        masterLogBrowser->setFont(font);
        qvLogDocument->setDefaultFont(font);
        vCoreLogDocument->setDefaultFont(font);
    }
    //
    // Globally invokable signals.
    //
    connect(this, &MainWindow::StartConnection, ConnectionManager, &QvConfigHandler::RestartConnection);
    connect(this, &MainWindow::StopConnection, ConnectionManager, &QvConfigHandler::StopConnection);
    connect(this, &MainWindow::RestartConnection, ConnectionManager, &QvConfigHandler::RestartConnection);
    //
    // Actions for right click the connection list
    //
    connectionListRCM_Menu->addAction(action_RCM_Start);
    connectionListRCM_Menu->addSeparator();
    connectionListRCM_Menu->addAction(action_RCM_Edit);
    connectionListRCM_Menu->addAction(action_RCM_EditJson);
    connectionListRCM_Menu->addAction(action_RCM_EditComplex);
    connectionListRCM_Menu->addSeparator();

    connectionListRCM_Menu->addAction(action_RCM_TestLatency);
    auto *methodMenu = connectionListRCM_Menu->addMenu(tr("Latency measurement and sorting"));
    connect(connectionListRCM_Menu, &QMenu::aboutToShow, this, [this, methodMenu] {
        const auto method = LatencyDisplay::method(GlobalConfig.networkConfig.latencyTestingMethod);
        action_RCM_TestLatency->setText(tr("Test latency with %1").arg(method));
        methodMenu->setTitle(tr("Latency measurement and sorting"));
    });
    auto *methods = new QActionGroup(methodMenu);
    for (auto method : { REALPING, TCPING, ICMPING })
    {
        auto *action = methodMenu->addAction(LatencyDisplay::method(method));
        action->setCheckable(true);
        methods->addAction(action);
        connect(methodMenu, &QMenu::aboutToShow, action, [action, method] {
            action->setText(LatencyDisplay::method(method));
            action->setChecked(GlobalConfig.networkConfig.latencyTestingMethod == method);
        });
        connect(action, &QAction::triggered, this, [method] {
            if (GlobalConfig.networkConfig.latencyTestingMethod == method)
                return;
            GlobalConfig.networkConfig.latencyTestingMethod = method;
            ConnectionManager->RefreshLatencyDisplay();
            SaveGlobalSettings();
        });
    }
    connectionListRCM_Menu->addAction(action_RCM_RealLatencyTest);
    auto *cancelTests = connectionListRCM_Menu->addAction(tr("Cancel latency tests"));
    const auto pendingSelection = [this] {
        QSet<ConnectionId> ids;
        const auto include = [&ids](const ConnectionId &id) {
            if (ConnectionManager->IsLatencyTestPending(id))
                ids.insert(id);
        };
        for (const auto &index : connectionTreeView->selectionModel()->selectedIndexes())
        {
            const auto id = modelHelper->Identifier(index);
            if (!id.isEmpty())
                include(id.connectionId);
            else
                for (const auto &node : ConnectionManager->GetConnections(id.groupId))
                    include(node);
        }
        return ids;
    };
    connect(connectionListRCM_Menu, &QMenu::aboutToShow, this, [this, cancelTests, pendingSelection] {
        cancelTests->setText(tr("Cancel latency tests"));
        cancelTests->setEnabled(!pendingSelection().isEmpty());
    });
    connect(cancelTests, &QAction::triggered, this, [pendingSelection] {
        ConnectionManager->CancelLatencyTests(pendingSelection());
    });

    connectionListRCM_Menu->addSeparator();
    connectionListRCM_Menu->addAction(action_RCM_SetAutoConnection);
    connectionListRCM_Menu->addSeparator();
    connectionListRCM_Menu->addAction(action_RCM_RenameConnection);
    connectionListRCM_Menu->addAction(action_RCM_DuplicateConnection);
    connectionListRCM_Menu->addAction(action_RCM_ResetStats);
    connectionListRCM_Menu->addAction(action_RCM_UpdateSubscription);
    connectionListRCM_Menu->addSeparator();

    connectionListRCM_Menu->addAction(action_RCM_DeleteConnection);

    //
    connect(action_RCM_Start, &QAction::triggered, this, &MainWindow::Action_Start);
    connect(action_RCM_SetAutoConnection, &QAction::triggered, this, &MainWindow::Action_SetAutoConnection);
    connect(action_RCM_Edit, &QAction::triggered, this, &MainWindow::Action_Edit);
    connect(action_RCM_EditJson, &QAction::triggered, this, &MainWindow::Action_EditJson);
    connect(action_RCM_EditComplex, &QAction::triggered, this, &MainWindow::Action_EditComplex);
    connect(action_RCM_TestLatency, &QAction::triggered, this, &MainWindow::Action_TestLatency);
    connect(action_RCM_RealLatencyTest, &QAction::triggered, this, &MainWindow::Action_TestRealLatency);
    connect(action_RCM_RenameConnection, &QAction::triggered, this, &MainWindow::Action_RenameConnection);
    connect(action_RCM_DuplicateConnection, &QAction::triggered, this, &MainWindow::Action_DuplicateConnection);
    connect(action_RCM_ResetStats, &QAction::triggered, this, &MainWindow::Action_ResetStats);
    connect(action_RCM_UpdateSubscription, &QAction::triggered, this, &MainWindow::Action_UpdateSubscription);
    connect(action_RCM_DeleteConnection, &QAction::triggered, this, &MainWindow::Action_DeleteConnections);
    //
    // Filter Menu
    //
    filterMenu->addAction(filterAction_ShowAll);
    filterMenu->addAction(filterAction_ShowConnected);
    filterMenu->addAction(filterAction_ShowDisconnected);
    filterMenu->addAction(filterAction_ShowAvailable);
    connect(filterAction_ShowAvailable, &QAction::triggered, this, [this] {
        SetConnectionFilterMode(ConnectionFilterMode::Available);
    });
    connect(filterAction_ShowAll, &QAction::triggered, this, [this] {
        SetConnectionFilterMode(qxray::base::view_state::ConnectionFilterMode::All);
    });
    connect(filterAction_ShowConnected, &QAction::triggered, this, [this] {
        SetConnectionFilterMode(qxray::base::view_state::ConnectionFilterMode::Connected);
    });
    connect(filterAction_ShowDisconnected, &QAction::triggered, this, [this] {
        SetConnectionFilterMode(qxray::base::view_state::ConnectionFilterMode::Disconnected);
    });
    filterBtn->setMenu(filterMenu);
    //
    // Sort Menu
    //
    sortMenu->addAction(sortAction_SortByName_Asc);
    sortMenu->addAction(sortAction_SortByName_Dsc);
    sortMenu->addSeparator();
    sortMenu->addAction(sortAction_SortByData_Asc);
    sortMenu->addAction(sortAction_SortByData_Dsc);
    sortMenu->addSeparator();
    sortMenu->addAction(sortAction_SortByPing_Asc);
    sortMenu->addAction(sortAction_SortByPing_Dsc);
    sortMenu->addSeparator();
    sortMenu->addAction(sortAction_SortByQuality_Dsc);
    sortMenu->addAction(sortAction_SortByQuality_Asc);
    connect(sortMenu, &QMenu::aboutToShow, this, [this] {
        const auto method = LatencyDisplay::method(GlobalConfig.networkConfig.latencyTestingMethod);
        sortAction_SortByPing_Asc->setText(tr("%1 median, ascending").arg(method));
        sortAction_SortByPing_Dsc->setText(tr("%1 median, descending").arg(method));
        sortAction_SortByQuality_Dsc->setText(tr("%1 quality, highest first").arg(method));
        sortAction_SortByQuality_Asc->setText(tr("%1 quality, lowest first").arg(method));
    });
    //
    connect(sortAction_SortByName_Asc, &QAction::triggered, [this] { SortConnectionList(ROLE_DISPLAYNAME, true); });
    connect(sortAction_SortByName_Dsc, &QAction::triggered, [this] { SortConnectionList(ROLE_DISPLAYNAME, false); });
    connect(sortAction_SortByData_Asc, &QAction::triggered, [this] { SortConnectionList(ROLE_DATA_USAGE, true); });
    connect(sortAction_SortByData_Dsc, &QAction::triggered, [this] { SortConnectionList(ROLE_DATA_USAGE, false); });
    connect(sortAction_SortByPing_Asc, &QAction::triggered, [this] { SortConnectionList(ROLE_LATENCY, true); });
    connect(sortAction_SortByPing_Dsc, &QAction::triggered, [this] { SortConnectionList(ROLE_LATENCY, false); });
    connect(sortAction_SortByQuality_Dsc, &QAction::triggered, [this] { SortConnectionList(ROLE_QUALITY, false); });
    connect(sortAction_SortByQuality_Asc, &QAction::triggered, [this] { SortConnectionList(ROLE_QUALITY, true); });
    //
    sortBtn->setMenu(sortMenu);
    // Apply the default view state on a first run. Saved state is restored by
    // QvStateObject::RestoreState when the main window is shown.
    RestoreViewState(QJsonObject{});
    //
    graphWidgetMenu->addAction(action_RCM_CopyGraph);
    connect(action_RCM_CopyGraph, &QAction::triggered, this, &MainWindow::Action_CopyGraphAsImage);
    //
    UpdateTrayPresentation();
    //
    // Find and start if there is an auto-connection
    const auto connectionStarted = StartAutoConnectionEntry();

    if (!connectionStarted && !ConnectionManager->GetConnections().isEmpty())
    {
        // Select the first connection.
        const auto groups = ConnectionManager->AllGroups();
        if (!groups.isEmpty())
        {
            const auto connections = ConnectionManager->GetConnections(groups.first());
            if (!connections.empty())
            {
                const auto index = modelHelper->GetConnectionPairIndex({ connections.first(), groups.first() });
                connectionTreeView->setCurrentIndex(index);
                on_connectionTreeView_clicked(index);
            }
        }
    }
    ReloadRecentConnectionList();
    //
    //
    if (!connectionStarted || !GlobalConfig.uiConfig.startMinimized)
        MWShowWindow();
    if (GlobalConfig.uiConfig.startMinimized)
        MWToggleVisibilitySetText();
    //
    CheckSubscriptionsUpdate();
    qvLogTimerId = startTimer(1000);
    auto checker = new QvUpdateChecker(this);
    connect(checker, &QvUpdateChecker::OnCheckUpdateCompleted, this, [this](bool hasUpdate, const QvUpdateInfo &updateInfo) {
        if (!hasUpdate)
            return;
        const auto versionMessage = QString("A new version of qxray has been found:" NEWLINE "v%1" NEWLINE NEWLINE "%2" NEWLINE
                                            "------------" NEWLINE "%3")
                                        .arg(updateInfo.tag)
                                        .arg(updateInfo.title)
                                        .arg(updateInfo.releaseNotes);
        const auto result = QvMessageBoxAsk(this, tr("qxray Update"), versionMessage, { Yes, No, Ignore });
        if (result == Yes)
        {
            const auto url = QUrl(updateInfo.downloadLink);
            if (url.isValid() && (url.scheme().compare("https", Qt::CaseInsensitive) == 0 ||
                                  url.scheme().compare("http", Qt::CaseInsensitive) == 0))
            {
                QvCoreApplication->OpenURL(updateInfo.downloadLink);
            }
            else
            {
                LOG("Refusing to open an update URL with an unsupported scheme.");
            }
        }
        else if (result == Ignore)
        {
            // Set and save ignored version.
            GlobalConfig.updateConfig.ignoredVersion = updateInfo.tag;
            SaveGlobalSettings();
        }
    });
    checker->CheckUpdate();
}

void MainWindow::ProcessCommand(QString command, QStringList commands, QMap<QString, QString> args)
{
    if (commands.isEmpty())
        return;
    if (command == "open")
    {
        const auto subcommand = commands.takeFirst();
        QvDialog *w;
        if (subcommand == "preference")
            w = new PreferencesWindow();
        else if (subcommand == "plugin")
            w = new PluginManageWindow();
        else if (subcommand == "group")
            w = new GroupManager();
        else if (subcommand == "import")
            w = new ImportConfigWindow();
        else
            return;
        w->processCommands(command, commands, args);
        w->exec();
        delete w;
    }
}

void MainWindow::timerEvent(QTimerEvent *event)
{
    if (event->timerId() == qvLogTimerId)
    {
        auto log = ReadLog().trimmed();
        if (!log.isEmpty())
        {
            pendingQvLog += NEWLINE + log;
            if (!logFlushTimer)
                FlushPendingLogs();
            else if (!logFlushTimer->isActive())
                logFlushTimer->start();
        }
    }
}

void MainWindow::keyPressEvent(QKeyEvent *e)
{
    if (focusWidget() == connectionTreeView)
    {
        const auto index = connectionTreeView->currentIndex();
        if (!index.isValid())
            return;
        if (e->key() == Qt::Key_Enter || e->key() == Qt::Key_Return)
        {
            const auto id = modelHelper->Identifier(index);
            if (!id.isEmpty())
                ConnectionManager->StartConnection(id);
            else
                modelHelper->ToggleGroup(id.groupId);
        }
        else if (e->key() == Qt::Key_F2)
            modelHelper->BeginRename(index);
        else if (e->key() == Qt::Key_Delete)
        {
            Action_DeleteConnections();
        }
    }

    if (e->key() == Qt::Key_Escape)
    {
        if (modelHelper->CancelRename())
            return;
        else if (this->isActiveWindow())
        {
            this->close();
        }
    }
    // Ctrl + Q = Exit
    else if (e->modifiers() & Qt::ControlModifier && e->key() == Qt::Key_Q)
    {
        if (QvMessageBoxAsk(this, tr("Quit qxray"), tr("Are you sure to exit qxray?")) == Yes)
            Action_Exit();
    }
    // Control + W = Close Window
    else if (e->modifiers() & Qt::ControlModifier && e->key() == Qt::Key_W)
    {
        if (this->isActiveWindow())
            this->close();
    }
}

void MainWindow::keyReleaseEvent(QKeyEvent *e)
{
    // Workaround of QtWidget not grabbing KeyDown and KeyUp in keyPressEvent
    if (e->key() == Qt::Key_Up || e->key() == Qt::Key_Down)
    {
        if (focusWidget() == connectionTreeView)
        {
            on_connectionTreeView_clicked(connectionTreeView->currentIndex());
        }
    }
}

void MainWindow::changeEvent(QEvent *e)
{

    if (e->type() == QEvent::WindowStateChange)
    {
        MWToggleVisibilitySetText();
    }
    QMainWindow::changeEvent(e);
}

void MainWindow::moveEvent(QMoveEvent *e)
{
    QMainWindow::moveEvent(e);
    if (!restoringUiState)
        ScheduleUiStateSave();
}

void MainWindow::resizeEvent(QResizeEvent *e)
{
    QMainWindow::resizeEvent(e);
    if (!restoringUiState)
        ScheduleUiStateSave();
}

void MainWindow::Action_Start()
{
    const auto id = modelHelper->Identifier(connectionTreeView->currentIndex());
    if (!id.isEmpty())
        ConnectionManager->StartConnection(id);
}

MainWindow::~MainWindow()
{
    // Covers shutdown paths that did not emit OnDisconnected. No native
    // settings are read or written if we have already released ownership.
    const auto restored = ClearSystemProxy();
    if (!restored.success)
        LOG("Failed to restore system proxy on exit: " + restored.errorMessage);
    FlushPendingLogs();
    FlushUiStateSave();
    delete modelHelper;
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    if (GlobalConfig.uiConfig.exitByCloseEvent)
    {
        Action_Exit();
    }
    else
    {
        MWHideWindow();
        event->ignore();
    }
}

void MainWindow::on_activatedTray(QSystemTrayIcon::ActivationReason reason)
{
#ifndef __APPLE__
    const auto toggleTriggerEvent = QSystemTrayIcon::Trigger;
#else
    const auto toggleTriggerEvent = QSystemTrayIcon::DoubleClick;
#endif
    if (reason == toggleTriggerEvent)
        MWToggleVisibility();
}

void MainWindow::Action_Exit()
{
    ConnectionManager->StopConnection();
    QvWidgetApplication->quit();
}

void MainWindow::on_preferencesBtn_clicked()
{
    PreferencesWindow{ this }.exec();
}

void MainWindow::on_clearlogButton_clicked()
{
    auto *document = masterLogBrowser->document();
    if (document == vCoreLogDocument)
        pendingVCoreLog.clear();
    else if (document == qvLogDocument)
        pendingQvLog.clear();
    document->clear();
}
void MainWindow::on_connectionTreeView_customContextMenuRequested(const QPoint &pos)
{
    const auto item = connectionTreeView->indexAt(pos);
    if (item.isValid())
    {
        // A context click on an existing multi-selection keeps all selected
        // rows, even when most are outside the viewport.
        if (!connectionTreeView->selectionModel()->isSelected(item))
            connectionTreeView->setCurrentIndex(item);
        else
            connectionTreeView->selectionModel()->setCurrentIndex(item, QItemSelectionModel::NoUpdate);
        const auto id = modelHelper->Identifier(item);
        const bool isConnection = !id.isEmpty();
        // Disable connection-specific settings.
        action_RCM_Start->setEnabled(isConnection);
        action_RCM_SetAutoConnection->setEnabled(isConnection);
        action_RCM_Edit->setEnabled(isConnection);
        action_RCM_EditJson->setEnabled(isConnection);
        action_RCM_EditComplex->setEnabled(isConnection);
        action_RCM_RenameConnection->setEnabled(isConnection);
        action_RCM_DuplicateConnection->setEnabled(isConnection);
        action_RCM_UpdateSubscription->setEnabled(!isConnection);
        action_RCM_RealLatencyTest->setEnabled(isConnection && ConnectionManager->IsConnected(id));
        connectionListRCM_Menu->popup(connectionTreeView->viewport()->mapToGlobal(pos));
    }
}

void MainWindow::Action_DeleteConnections()
{
    QList<ConnectionGroupPair> connlist;
    QList<GroupId> groupsList;

    for (const auto &item : connectionTreeView->selectionModel()->selectedIndexes())
    {
        const auto identifier = modelHelper->Identifier(item);
        if (!identifier.isEmpty())
        {
            // Simply add the connection id
            connlist.append(identifier);
            continue;
        }

        for (const auto &conns : ConnectionManager->GetConnections(identifier.groupId))
        {
            connlist.append(ConnectionGroupPair{ conns, identifier.groupId });
        }

        const auto message = tr("Do you want to remove this group as well?") + NEWLINE + tr("Group: ") + GetDisplayName(identifier.groupId);
        if (QvMessageBoxAsk(this, tr("Removing Connection"), message) == Yes)
        {
            groupsList << identifier.groupId;
        }
    }

    const auto strRemoveConnTitle = tr("Removing Connection(s)", "", connlist.count());
    const auto strRemoveConnContent = tr("Are you sure to remove selected connection(s)?", "", connlist.count());
    if (QvMessageBoxAsk(this, strRemoveConnTitle, strRemoveConnContent) != Yes)
    {
        return;
    }

    for (const auto &conn : connlist)
    {
        ConnectionManager->RemoveConnectionFromGroup(conn.connectionId, conn.groupId);
    }

    for (const auto &group : groupsList)
    {
        ConnectionManager->DeleteGroup(group);
    }
}

void MainWindow::on_importConfigButton_clicked()
{
    ImportConfigWindow w(this);
    w.PerformImportConnection();
}

void MainWindow::Action_EditComplex()
{
    const auto id = modelHelper->Identifier(connectionTreeView->currentIndex());
    if (!id.isEmpty())
    {
        CONFIGROOT root = ConnectionManager->GetConnectionRoot(id.connectionId);
        bool isChanged = false;
        //
        LOG("INFO: Opening route editor.");
        RouteEditor routeWindow(root, this);
        root = routeWindow.OpenEditor();
        isChanged = routeWindow.result() == QDialog::Accepted;
        if (isChanged)
        {
            ConnectionManager->UpdateConnection(id.connectionId, root);
        }
    }
}

void MainWindow::on_subsButton_clicked()
{
    GroupManager().exec();
}

void MainWindow::OnDisconnected(const ConnectionGroupPair &id)
{
    Q_UNUSED(id)
    ResetPendingStats();
    tray_NodeConnected = false;
    tray_action_Start->setEnabled(true);
    tray_action_Stop->setEnabled(false);
    tray_action_Restart->setEnabled(false);
    lastConnected = id;
    locateBtn->setEnabled(false);
    if (!GlobalConfig.uiConfig.quietMode)
    {
        QvWidgetApplication->ShowTrayMessage(tr("Disconnected from: ") + GetDisplayName(id.connectionId));
    }
    qvAppTrayIcon->setToolTip(TRAY_TOOLTIP_PREFIX);
    netspeedLabel->setText("0.00 B/s" NEWLINE "0.00 B/s");
    dataamountLabel->setText("0.00 B" NEWLINE "0.00 B");
    connetionStatusLabel->setText(tr("Not Connected"));
    MWClearSystemProxy();
}

void MainWindow::OnConnected(const ConnectionGroupPair &id)
{
    Q_UNUSED(id)
    ResetPendingStats();
    tray_NodeConnected = true;
    RefreshSystemProxyStateFromSystem();
    tray_action_Start->setEnabled(false);
    tray_action_Stop->setEnabled(true);
    tray_action_Restart->setEnabled(true);
    lastConnected = id;
    locateBtn->setEnabled(true);
    on_clearlogButton_clicked();
    auto name = GetDisplayName(id.connectionId);
    if (!GlobalConfig.uiConfig.quietMode)
    {
        QvWidgetApplication->ShowTrayMessage(tr("Connected: ") + name);
    }
    qvAppTrayIcon->setToolTip(TRAY_TOOLTIP_PREFIX NEWLINE + tr("Connected: ") + name);
    connetionStatusLabel->setText(tr("Connected: ") + name);
    //
    GlobalConfig.uiConfig.recentConnections.removeAll(id);
    GlobalConfig.uiConfig.recentConnections.push_front(id);
    ReloadRecentConnectionList();
    //
    QTimer::singleShot(1000, ConnectionManager, [id]() {
        // After the kernel initialization is complete, we can test the delay without worry
        if (GlobalConfig.advancedConfig.testLatencyOnConnected)
        {
            ConnectionManager->StartLatencyTest(id.connectionId);
        }
    });
    if (GlobalConfig.inboundConfig.systemProxySettings.setSystemProxy)
    {
        MWSetSystemProxy(false);
    }
}

void MainWindow::OnStatsAvailable(const ConnectionGroupPair &id, const QMap<StatisticsType, QvStatsSpeedData> &data)
{
    if (!ConnectionManager->IsConnected(id))
        return;
    // This may not be, or may not precisely be, speed per second if the backend
    // has "any" latency. (Hope not...)
    //
    QMap<SpeedWidget::GraphType, long> pointData;
    bool isOutbound = GlobalConfig.uiConfig.graphConfig.useOutboundStats;
    bool hasDirect = isOutbound && GlobalConfig.uiConfig.graphConfig.hasDirectStats;
    for (const auto &[type, data] : data.toStdMap())
    {
        const auto upSpeed = data.first.first;
        const auto downSpeed = data.first.second;
        switch (type)
        {
            case API_INBOUND:
                if (!isOutbound)
                {
                    pointData[SpeedWidget::INBOUND_UP] = upSpeed;
                    pointData[SpeedWidget::INBOUND_DOWN] = downSpeed;
                }
                break;
            case API_OUTBOUND_PROXY:
                if (isOutbound)
                {
                    pointData[SpeedWidget::OUTBOUND_PROXY_UP] = upSpeed;
                    pointData[SpeedWidget::OUTBOUND_PROXY_DOWN] = downSpeed;
                }
                break;
            case API_OUTBOUND_DIRECT:
                if (hasDirect)
                {
                    pointData[SpeedWidget::OUTBOUND_DIRECT_UP] = upSpeed;
                    pointData[SpeedWidget::OUTBOUND_DIRECT_DOWN] = downSpeed;
                }
                break;
            case API_OUTBOUND_BLACKHOLE: break;
        }
    }

    const auto upSpeed = data[CurrentStatAPIType].first.first;
    const auto downSpeed = data[CurrentStatAPIType].first.second;
    auto totalSpeedUp = FormatBytes(upSpeed) + "/s";
    auto totalSpeedDown = FormatBytes(downSpeed) + "/s";
    auto totalDataUp = FormatBytes(data[CurrentStatAPIType].second.first);
    auto totalDataDown = FormatBytes(data[CurrentStatAPIType].second.second);
    //
    pendingStatsPoint = pointData;
    pendingNetSpeedText = totalSpeedUp + NEWLINE + totalSpeedDown;
    pendingDataAmountText = totalDataUp + NEWLINE + totalDataDown;
    pendingTrayTooltip = TRAY_TOOLTIP_PREFIX NEWLINE + tr("Connected: ") + GetDisplayName(id.connectionId) + //
                         NEWLINE "Up: " + totalSpeedUp + " Down: " + totalSpeedDown;
    hasPendingStatsPoint = true;
    if (!statsUpdateTimer || !statsLastChartUpdate.isValid() || statsLastChartUpdate.elapsed() >= STATS_UI_MIN_INTERVAL_MS)
    {
        FlushPendingStatsPoint();
    }
    else if (!statsUpdateTimer->isActive())
    {
        const qint64 remaining = STATS_UI_MIN_INTERVAL_MS - statsLastChartUpdate.elapsed();
        statsUpdateTimer->start(static_cast<int>(qMax<qint64>(1, remaining)));
    }
}

void MainWindow::FlushPendingStatsPoint()
{
    if (statsUpdateTimer)
        statsUpdateTimer->stop();
    if (!hasPendingStatsPoint)
        return;
    hasPendingStatsPoint = false;
    if (speedChartWidget)
        speedChartWidget->AddPointData(pendingStatsPoint);
    pendingStatsPoint.clear();
    netspeedLabel->setText(pendingNetSpeedText);
    dataamountLabel->setText(pendingDataAmountText);
    qvAppTrayIcon->setToolTip(pendingTrayTooltip);
    pendingNetSpeedText.clear();
    pendingDataAmountText.clear();
    pendingTrayTooltip.clear();
    statsLastChartUpdate.restart();
}

void MainWindow::ResetPendingStats()
{
    if (statsUpdateTimer)
        statsUpdateTimer->stop();
    hasPendingStatsPoint = false;
    pendingStatsPoint.clear();
    pendingNetSpeedText.clear();
    pendingDataAmountText.clear();
    pendingTrayTooltip.clear();
    statsLastChartUpdate.invalidate();
}

void MainWindow::OnVCoreLogAvailable(const ConnectionGroupPair &id, const QString &log)
{
    Q_UNUSED(id);
    const QString line = log.trimmed();
    if (line.isEmpty())
        return;
    if (!pendingVCoreLog.isEmpty())
        pendingVCoreLog += NEWLINE;
    pendingVCoreLog += line;
    const int maxLines = qMax(1, GlobalConfig.uiConfig.maximumLogLines);
    if (pendingVCoreLog.count(QLatin1Char('\n')) + 1 >= maxLines)
    {
        FlushPendingLogs();
        return;
    }
    if (!logFlushTimer)
    {
        FlushPendingLogs();
        return;
    }
    if (!logFlushTimer->isActive())
        logFlushTimer->start();
}

void MainWindow::FlushPendingLogs()
{
    if (logFlushTimer)
        logFlushTimer->stop();
    if (!pendingVCoreLog.isEmpty())
    {
        const QString chunk = pendingVCoreLog;
        pendingVCoreLog.clear();
        FastAppendTextDocument(chunk, vCoreLogDocument);
    }
    if (!pendingQvLog.isEmpty())
    {
        const QString chunk = pendingQvLog;
        pendingQvLog.clear();
        FastAppendTextDocument(chunk, qvLogDocument);
    }
    TrimLogDocument(vCoreLogDocument);
    TrimLogDocument(qvLogDocument);
}

void MainWindow::OnEditRequested(const ConnectionId &id)
{
    auto outBoundRoot = ConnectionManager->GetConnectionRoot(id);
    CONFIGROOT root;
    bool isChanged;

    if (IsComplexConfig(outBoundRoot))
    {
        LOG("INFO: Opening route editor.");
        RouteEditor routeWindow(outBoundRoot, this);
        root = routeWindow.OpenEditor();
        isChanged = routeWindow.result() == QDialog::Accepted;
    }
    else
    {
        LOG("INFO: Opening single connection edit window.");
        auto out = OUTBOUND(outBoundRoot["outbounds"].toArray().first().toObject());
        OutboundEditor w(out, this);
        auto outboundEntry = w.OpenEditor();
        isChanged = w.result() == QDialog::Accepted;
        QJsonArray outboundsList;
        outboundsList.push_back(outboundEntry);
        root.insert("outbounds", outboundsList);
    }

    if (isChanged)
    {
        ConnectionManager->UpdateConnection(id, root);
    }
}
void MainWindow::OnEditJsonRequested(const ConnectionId &id)
{
    JsonEditor w(ConnectionManager->GetConnectionRoot(id), this);
    auto root = CONFIGROOT(w.OpenEditor());

    if (w.result() == QDialog::Accepted)
    {
        ConnectionManager->UpdateConnection(id, root);
    }
}

void MainWindow::OnLogScrollbarValueChanged(int value)
{
    if (masterLogBrowser->verticalScrollBar()->maximum() == value)
        qvLogAutoScoll = true;
    else
        qvLogAutoScoll = false;
}

void MainWindow::on_locateBtn_clicked()
{
    auto id = KernelInstance->CurrentConnection();
    if (!id.isEmpty())
    {
        const auto index = modelHelper->GetConnectionPairIndex(id);
        connectionTreeView->setCurrentIndex(index);
        connectionTreeView->scrollTo(index);
        on_connectionTreeView_clicked(index);
    }
}

void MainWindow::Action_RenameConnection()
{
    modelHelper->BeginRename(connectionTreeView->currentIndex());
}

void MainWindow::Action_DuplicateConnection()
{
    QList<ConnectionGroupPair> connlist;

    for (const auto &item : connectionTreeView->selectionModel()->selectedIndexes())
    {
        const auto id = modelHelper->Identifier(item);
        if (!id.isEmpty())
            connlist.append(id);
    }

    LOG("Selected ", connlist.count(), " items");

    const auto strDupConnTitle = tr("Duplicating Connection(s)", "", connlist.count());
    const auto strDupConnContent = tr("Are you sure to duplicate these connection(s)?", "", connlist.count());
    if (connlist.count() > 1 && QvMessageBoxAsk(this, strDupConnTitle, strDupConnContent) != Yes)
    {
        return;
    }

    for (const auto &conn : connlist)
    {
        ConnectionManager->CreateConnection(ConnectionManager->GetConnectionRoot(conn.connectionId),
                                            GetDisplayName(conn.connectionId) + tr(" (Copy)"), conn.groupId);
    }
}

void MainWindow::Action_Edit()
{
    const auto id = modelHelper->Identifier(connectionTreeView->currentIndex());
    if (!id.isEmpty())
        OnEditRequested(id.connectionId);
}

void MainWindow::Action_EditJson()
{
    const auto id = modelHelper->Identifier(connectionTreeView->currentIndex());
    if (!id.isEmpty())
        OnEditJsonRequested(id.connectionId);
}

void MainWindow::on_chartVisibilityBtn_clicked()
{
    speedChartHolderWidget->setVisible(!speedChartWidget->isVisible());
    ScheduleUiStateSave();
}

void MainWindow::on_logVisibilityBtn_clicked()
{
    masterLogBrowser->setVisible(!masterLogBrowser->isVisible());
    ScheduleUiStateSave();
}

void MainWindow::on_clearChartBtn_clicked()
{
    ResetPendingStats();
    speedChartWidget->Clear();
}

void MainWindow::on_masterLogBrowser_textChanged()
{
    if (!qvLogAutoScoll)
        return;
    auto bar = masterLogBrowser->verticalScrollBar();
    bar->setValue(bar->maximum());
}

void MainWindow::Action_SetAutoConnection()
{
    auto current = connectionTreeView->currentIndex();
    if (current.isValid())
    {
        const auto identifier = modelHelper->Identifier(current);
        if (identifier.isEmpty())
            return;
        GlobalConfig.autoStartId = identifier;
        GlobalConfig.autoStartBehavior = AUTO_CONNECTION_FIXED;
        if (!GlobalConfig.uiConfig.quietMode)
        {
            QvWidgetApplication->ShowTrayMessage(tr("%1 has been set as auto connect.").arg(GetDisplayName(identifier.connectionId)));
        }
        SaveGlobalSettings();
    }
}

void MainWindow::Action_ResetStats()
{
    const auto id = modelHelper->Identifier(connectionTreeView->currentIndex());
    if (!id.isEmpty())
        ConnectionManager->ClearConnectionUsage(id);
    else if (id.groupId != NullGroupId)
        ConnectionManager->ClearGroupUsage(id.groupId);
}

void MainWindow::Action_UpdateSubscription()
{
    const auto id = modelHelper->Identifier(connectionTreeView->currentIndex());
    if (!id.isEmpty() || id.groupId == NullGroupId)
        return;
    const auto groupInfo = ConnectionManager->GetGroupMetaObject(id.groupId);
    if (groupInfo.isSubscription)
    {
        if (IsPlainHttpUrl(groupInfo.subscriptionOption.address) &&
            QvMessageBoxAsk(this, tr("Insecure Subscription"),
                            tr("This subscription uses plain HTTP, so its contents can be replaced by a network attacker. "
                               "Continue anyway? Prefer an HTTPS subscription link.")) != Yes)
            return;
        ConnectionManager->UpdateSubscriptionAsync(id.groupId);
    }
    else
        QvMessageBoxInfo(this, tr("Update Subscription"), tr("Selected group is not a subscription"));
}

void MainWindow::Action_TestLatency()
{
    for (const auto &index : connectionTreeView->selectionModel()->selectedIndexes())
    {
        const auto id = modelHelper->Identifier(index);
        if (!id.isEmpty())
            ConnectionManager->StartLatencyTest(id.connectionId);
        else if (id.groupId != NullGroupId)
            ConnectionManager->StartLatencyTest(id.groupId);
    }
}

void MainWindow::Action_TestRealLatency()
{
    for (const auto &index : connectionTreeView->selectionModel()->selectedIndexes())
    {
        const auto id = modelHelper->Identifier(index);
        if (!id.isEmpty() && ConnectionManager->IsConnected(id))
            ConnectionManager->StartActiveLatencyTest(id.connectionId);
    }
}

void MainWindow::Action_CopyGraphAsImage()
{
    const auto image = speedChartWidget->grab();
    qApp->clipboard()->setImage(image.toImage());
}

void MainWindow::on_pluginsBtn_clicked()
{
    PluginManageWindow(this).exec();
}

void MainWindow::on_newConnectionBtn_clicked()
{
    OutboundEditor w(OUTBOUND{}, this);
    auto outboundEntry = w.OpenEditor();
    bool isChanged = w.result() == QDialog::Accepted;
    if (isChanged)
    {
        const auto alias = w.GetFriendlyName();
        OUTBOUNDS outboundsList;
        outboundsList.push_back(outboundEntry);
        CONFIGROOT root;
        root.insert("outbounds", outboundsList);
        const auto item = connectionTreeView->currentIndex();
        const auto id = item.isValid() ? modelHelper->Identifier(item).groupId : DefaultGroupId;
        ConnectionManager->CreateConnection(root, alias, id);
    }
}

void MainWindow::on_newComplexConnectionBtn_clicked()
{
    RouteEditor w({}, this);
    auto root = w.OpenEditor();
    bool isChanged = w.result() == QDialog::Accepted;
    if (isChanged)
    {
        const auto item = connectionTreeView->currentIndex();
        const auto id = item.isValid() ? modelHelper->Identifier(item).groupId : DefaultGroupId;
        ConnectionManager->CreateConnection(root, QJsonIO::GetValue(root, "outbounds", 0, "tag").toString(), id);
    }
}

void MainWindow::on_collapseGroupsBtn_clicked()
{
    if (modelHelper->HasExpandedGroups())
        modelHelper->CollapseAllGroups();
    else
        modelHelper->ExpandAllGroups();
    UpdateCollapseGroupsButton();
}

void MainWindow::Action_CopyRecentLogs()
{
    const auto lines = SplitLines(masterLogBrowser->document()->toPlainText());
    bool accepted = false;
    const auto line = QInputDialog::getInt(this, tr("Copy latest logs"), tr("Number of lines of logs to copy"), 20, 0, 2500, 1, &accepted);
    if (!accepted)
        return;
    const auto totalLinesCount = lines.count();
    const auto linesToCopy = std::min((int) totalLinesCount, line);
    QStringList result;
    for (auto i = totalLinesCount - linesToCopy; i < totalLinesCount; i++)
    {
        result.append(lines[i]);
    }
    qApp->clipboard()->setText(result.join(NEWLINE));
}

void MainWindow::on_connectionTreeView_doubleClicked(const QModelIndex &index)
{
    const auto id = modelHelper->Identifier(index);
    if (!id.isEmpty())
        ConnectionManager->StartConnection(id);
}

void MainWindow::on_connectionTreeView_clicked(const QModelIndex &index)
{
    if (index.isValid())
        infoWidget->ShowDetails(modelHelper->Identifier(index));
}
