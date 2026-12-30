#include "ConnectionInfoWidget.hpp"

#include "core/CoreUtils.hpp"
#include "core/connection/Serialization.hpp"
#include "ui/common/QRCodeHelper.hpp"
#include "ui/widgets/common/WidgetUIBase.hpp"
#include "ui/widgets/styles/PineJadeTheme.hpp"
#include "utils/QvHelpers.hpp"

#include <QFrame>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QLabel>
#include <QPushButton>
#include <QStyle>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <functional>

constexpr auto INDEX_CONNECTION = 0;
constexpr auto INDEX_GROUP = 1;
constexpr int GROUP_DETAILS_REFRESH_DELAY_MS = 120;

namespace
{
    quint64 HashCombine(quint64 seed, quint64 value)
    {
        return seed ^ (value + 0x9e3779b97f4a7c15ULL + (seed << 6) + (seed >> 2));
    }

    quint64 HashJsonValue(const QJsonValue &value, quint64 seed = 0);

    quint64 HashJsonObject(const QJsonObject &object, quint64 seed)
    {
        seed = HashCombine(seed, 6);
        for (auto it = object.constBegin(); it != object.constEnd(); ++it)
        {
            seed = HashCombine(seed, static_cast<quint64>(qHash(it.key())));
            seed = HashJsonValue(it.value(), seed);
        }
        return HashCombine(seed, 7);
    }

    quint64 HashJsonValue(const QJsonValue &value, quint64 seed)
    {
        switch (value.type())
        {
            case QJsonValue::Null: return HashCombine(seed, 1);
            case QJsonValue::Bool: return HashCombine(seed, value.toBool() ? 3 : 2);
            case QJsonValue::Double: return HashCombine(seed, static_cast<quint64>(std::hash<double>{}(value.toDouble())));
            case QJsonValue::String: return HashCombine(seed, static_cast<quint64>(qHash(value.toString())));
            case QJsonValue::Array:
            {
                seed = HashCombine(seed, 4);
                for (const QJsonValue item : value.toArray())
                    seed = HashJsonValue(item, seed);
                return HashCombine(seed, 5);
            }
            case QJsonValue::Object:
            {
                return HashJsonObject(value.toObject(), seed);
            }
            default: return HashCombine(seed, 0);
        }
    }
}

QvMessageBusSlotImpl(ConnectionInfoWidget)
{
    switch (msg)
    {
        MBRetranslateDefaultImpl;
        MBUpdateColorSchemeDefaultImpl;
        case HIDE_WINDOWS:
        case SHOW_WINDOWS: break;
    }
}

void ConnectionInfoWidget::updateColorScheme()
{
    latencyBtn->setIcon(QIcon(qxray_COLORSCHEME_FILE("ping_gauge")));
    deleteBtn->setIcon(QIcon(qxray_COLORSCHEME_FILE("ashbin")));
    editBtn->setIcon(QIcon(qxray_COLORSCHEME_FILE("edit")));
    editJsonBtn->setIcon(QIcon(qxray_COLORSCHEME_FILE("code")));
    if (heroIcon)
        heroIcon->setPixmap(QIcon(qxray_COLORSCHEME_FILE("globe")).pixmap(26, 26));
    RefreshQrBlur();
    qrLabel->setPixmap(IsComplexConfig(connectionId) ? QPixmap(":/assets/icons/qxray.png") : (isRealPixmapShown ? qrPixmap : qrPixmapBlured));
    UpdateHeroState();
}

ConnectionInfoWidget::ConnectionInfoWidget(QWidget *parent) : QWidget(parent)
{
    setupUi(this);
    // Replace the original tall form with a compact connection card. The
    // original widgets stay alive: primary metrics are promoted into the
    // header strip and the complete form (QR, links, group fields) moves into
    // the expandable details panel.
    delete verticalLayout;
    delete line;
    line = nullptr;
    auto *root = new QVBoxLayout(this);
    verticalLayout = root;
    root->setContentsMargins(26, 20, 26, 18);
    root->setSpacing(0);

    auto *heroRow = new QHBoxLayout();
    heroRow->setSpacing(14);
    heroIcon = new QLabel(this);
    heroIcon->setObjectName("heroIcon");
    heroIcon->setFixedSize(48, 48);
    heroIcon->setAlignment(Qt::AlignCenter);
    heroRow->addWidget(heroIcon, 0, Qt::AlignTop);

    // Keep the title block, the hero icon and the primary actions on one
    // horizontal center line. Without a stable block height, an empty
    // protocol label collapses and the title drifts toward the icon's top.
    auto *titleBlock = new QWidget(this);
    titleBlock->setObjectName("heroTitleBlock");
    titleBlock->setFixedHeight(48);
    auto *titleColumn = new QVBoxLayout(titleBlock);
    titleColumn->setContentsMargins(0, 0, 0, 0);
    titleColumn->setSpacing(1);
    connNameLabel->setObjectName("heroTitleLabel");
    connNameLabel->setTextFormat(Qt::PlainText);
    connNameLabel->setMaximumWidth(260);
    heroProtocolLabel = new QLabel(this);
    heroProtocolLabel->setObjectName("heroProtocolLabel");
    heroProtocolLabel->setTextFormat(Qt::PlainText);
    heroProtocolLabel->setFixedHeight(16);
    // Center the text block inside the fixed-height title column. If a node
    // has no protocol label, the title alone is centered against the icon.
    titleColumn->addStretch(1);
    titleColumn->addWidget(connNameLabel);
    titleColumn->addWidget(heroProtocolLabel);
    titleColumn->addStretch(1);
    heroRow->addWidget(titleBlock, 1, Qt::AlignTop);

    auto *actionsColumn = new QVBoxLayout();
    // 6px top offset + 36px buttons = center at 24px, matching the 48px icon.
    actionsColumn->setContentsMargins(0, 6, 0, 0);
    actionsColumn->setSpacing(6);
    auto *primaryActions = new QHBoxLayout();
    primaryActions->setSpacing(8);
    statusPill = new QLabel(this);
    statusPill->setObjectName("statusPill");
    statusPill->setProperty("state", "offline");
    statusPill->setAlignment(Qt::AlignCenter);
    primaryActions->addWidget(statusPill);
    connectBtn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    connectBtn->setIconSize(QSize(15, 15));
    connectBtn->setCursor(Qt::PointingHandCursor);
    primaryActions->addWidget(connectBtn);
    actionsColumn->addLayout(primaryActions);

    auto *secondaryActions = new QHBoxLayout();
    secondaryActions->setSpacing(4);
    secondaryActions->addStretch(1);
    for (auto *button : { editBtn, editJsonBtn, latencyBtn, deleteBtn })
    {
        button->setToolButtonStyle(Qt::ToolButtonIconOnly);
        button->setCursor(Qt::PointingHandCursor);
        button->setFixedSize(32, 30);
        secondaryActions->addWidget(button);
    }
    editBtn->setToolTip(tr("Edit"));
    editJsonBtn->setToolTip(tr("Edit as JSON"));
    latencyBtn->setToolTip(tr("Test Latency"));
    deleteBtn->setToolTip(tr("Delete"));
    actionsColumn->addLayout(secondaryActions);
    heroRow->addLayout(actionsColumn);
    root->addLayout(heroRow);
    root->addSpacing(16);

    heroDivider = new QFrame(this);
    heroDivider->setObjectName("heroDivider");
    heroDivider->setFixedHeight(1);
    root->addWidget(heroDivider);
    root->addSpacing(14);

    auto *metricsRow = new QHBoxLayout();
    metricsRow->setSpacing(14);
    const auto addMetric = [this, metricsRow](const QString &caption, QLabel *&valueLabel, const char *valueName) {
        auto *column = new QVBoxLayout();
        column->setSpacing(4);
        auto *captionLabel = new QLabel(caption, this);
        captionLabel->setObjectName("metricCaption");
        valueLabel = new QLabel(this);
        valueLabel->setObjectName(valueName);
        valueLabel->setTextFormat(Qt::PlainText);
        column->addWidget(captionLabel);
        column->addWidget(valueLabel);
        metricsRow->addLayout(column, 1);
    };
    addMetric(tr("Server Address"), endpointValueLabel, "metricValue");
    addMetric(tr("Local Proxy"), localProxyValueLabel, "metricValue");
    addMetric(tr("Current Latency"), latencyValueLabel, "latencyValue");
    latencyValueLabel->setProperty("quality", "muted");
    root->addLayout(metricsRow);

    auto *detailsRow = new QHBoxLayout();
    detailsRow->addStretch(1);
    detailsToggleBtn = new QToolButton(this);
    detailsToggleBtn->setObjectName("detailsToggleBtn");
    detailsToggleBtn->setCheckable(true);
    detailsToggleBtn->setChecked(false);
    detailsToggleBtn->setArrowType(Qt::DownArrow);
    detailsToggleBtn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    detailsToggleBtn->setText(tr("Show details"));
    detailsToggleBtn->setCursor(Qt::PointingHandCursor);
    detailsRow->addWidget(detailsToggleBtn);
    root->addSpacing(10);
    root->addLayout(detailsRow);
    connect(detailsToggleBtn, &QToolButton::toggled, this, [this](bool expanded) {
        detailsPanel->setVisible(expanded);
        detailsToggleBtn->setArrowType(expanded ? Qt::UpArrow : Qt::DownArrow);
        detailsToggleBtn->setText(expanded ? tr("Hide details") : tr("Show details"));
    });

    detailsPanel = new QFrame(this);
    detailsPanel->setObjectName("detailsPanel");
    auto *detailsLayout = new QVBoxLayout(detailsPanel);
    detailsLayout->setContentsMargins(16, 14, 16, 14);

    auto *diagnosticsPanel = new QFrame(detailsPanel);
    diagnosticsPanel->setObjectName("latencyDiagnosticsPanel");
    auto *diagnosticsLayout = new QVBoxLayout(diagnosticsPanel);
    diagnosticsLayout->setContentsMargins(12, 10, 12, 10);
    diagnosticsLayout->setSpacing(6);
    auto *diagnosticsTitle = new QLabel(tr("Latency diagnostics & history"), diagnosticsPanel);
    diagnosticsTitle->setObjectName("metricCaption");
    diagnosticsLayout->addWidget(diagnosticsTitle);
    latencyDetailsLabel = new QLabel(tr("No latency report yet."), diagnosticsPanel);
    latencyDetailsLabel->setObjectName("latencyDetailsLabel");
    latencyDetailsLabel->setWordWrap(true);
    latencyDetailsLabel->setTextFormat(Qt::PlainText);
    latencyDetailsLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    diagnosticsLayout->addWidget(latencyDetailsLabel);
    latencyTrendLabel = new QLabel(tr("Trend: insufficient history"), diagnosticsPanel);
    latencyTrendLabel->setObjectName("latencyTrendLabel");
    latencyTrendLabel->setWordWrap(true);
    latencyTrendLabel->setTextFormat(Qt::PlainText);
    latencyTrendLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    diagnosticsLayout->addWidget(latencyTrendLabel);
    auto *bandwidthRow = new QHBoxLayout();
    bandwidthRow->setSpacing(8);
    bandwidthDownloadBtn = new QPushButton(tr("Test download"), diagnosticsPanel);
    bandwidthDownloadBtn->setObjectName("bandwidthDownloadBtn");
    bandwidthDownloadBtn->setCursor(Qt::PointingHandCursor);
    bandwidthUploadBtn = new QPushButton(tr("Test upload"), diagnosticsPanel);
    bandwidthUploadBtn->setObjectName("bandwidthUploadBtn");
    bandwidthUploadBtn->setCursor(Qt::PointingHandCursor);
    bandwidthRow->addWidget(bandwidthDownloadBtn);
    bandwidthRow->addWidget(bandwidthUploadBtn);
    bandwidthRow->addStretch(1);
    diagnosticsLayout->addLayout(bandwidthRow);
    bandwidthSummaryLabel = new QLabel(tr("Speed test not run"), diagnosticsPanel);
    bandwidthSummaryLabel->setObjectName("bandwidthSummaryLabel");
    bandwidthSummaryLabel->setWordWrap(true);
    bandwidthSummaryLabel->setTextFormat(Qt::PlainText);
    bandwidthSummaryLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    diagnosticsLayout->addWidget(bandwidthSummaryLabel);
    detailsLayout->addWidget(diagnosticsPanel);
    detailsLayout->addSpacing(8);
    detailsLayout->addWidget(stackedWidget);
    root->addSpacing(10);
    root->addWidget(detailsPanel);
    detailsPanel->setVisible(false);
    UpdateLocalProxy();
    //
    QvMessageBusConnect(ConnectionInfoWidget);
    groupDetailsRefreshTimer = new QTimer(this);
    groupDetailsRefreshTimer->setSingleShot(true);
    groupDetailsRefreshTimer->setInterval(GROUP_DETAILS_REFRESH_DELAY_MS);
    connect(groupDetailsRefreshTimer, &QTimer::timeout, this, &ConnectionInfoWidget::RefreshSelectedGroupDetails);
    updateColorScheme();
    //
    shareLinkTxt->setAutoFillBackground(true);
    shareLinkTxt->setCursor(QCursor(Qt::CursorShape::IBeamCursor));
    shareLinkTxt->installEventFilter(this);
    groupSubsLinkTxt->installEventFilter(this);
    qrLabel->installEventFilter(this);
    //
    connect(ConnectionManager, &QvConfigHandler::OnConnected, this, &ConnectionInfoWidget::OnConnected);
    connect(ConnectionManager, &QvConfigHandler::OnDisconnected, this, &ConnectionInfoWidget::OnDisConnected);
    connect(ConnectionManager, &QvConfigHandler::OnGroupRenamed, this, &ConnectionInfoWidget::OnGroupRenamed);
    connect(ConnectionManager, &QvConfigHandler::OnConnectionRenamed, this, [this](const ConnectionId &id, const QString &, const QString &) {
        // ConfigHandler emits OnConnectionRenamed before committing the new
        // display name, so refresh from the next event-loop turn.
        if (connectionId == id && connectionId != NullConnectionId)
        {
            QTimer::singleShot(0, this, [this, id]() {
                if (connectionId == id && ConnectionManager->IsValidId(id))
                    ShowDetails({ id, groupId });
            });
        }
        else if (connectionId == NullConnectionId && groupId != NullGroupId && ConnectionManager->IsValidId(groupId) &&
                 ConnectionManager->GetConnections(groupId).contains(id))
        {
            ScheduleGroupDetailsRefresh();
        }
    });
    connect(ConnectionManager, &QvConfigHandler::OnConnectionModified, this, &ConnectionInfoWidget::OnConnectionModified);
    connect(ConnectionManager, &QvConfigHandler::OnConnectionLinkedWithGroup, this, &ConnectionInfoWidget::OnConnectionModified_Pair);
    connect(ConnectionManager, &QvConfigHandler::OnConnectionRemovedFromGroup, this, &ConnectionInfoWidget::OnConnectionModified_Pair);
    connect(ConnectionManager, &QvConfigHandler::OnSubscriptionAsyncUpdateFinished, this, [this](const GroupId &gid) {
        if (connectionId == NullConnectionId && groupId == gid)
            ScheduleGroupDetailsRefresh();
    });
    connect(ConnectionManager, &QvConfigHandler::OnLatencyTestStarted, this, [this](const ConnectionId &id) {
        if (id != connectionId || connectionId == NullConnectionId)
            return;
        latencyValueLabel->setText(tr("Testing..."));
        latencyValueLabel->setProperty("quality", "muted");
        latencyValueLabel->setToolTip({});
        latencyValueLabel->style()->unpolish(latencyValueLabel);
        latencyValueLabel->style()->polish(latencyValueLabel);
    });
    connect(ConnectionManager, &QvConfigHandler::OnLatencyTestFinished, this, [this](const ConnectionId &id, const int average) {
        if (id == connectionId && connectionId != NullConnectionId)
        {
            UpdateLatencyDisplay(average);
            UpdateLatencyDetails();
        }
    });
    connect(ConnectionManager, &QvConfigHandler::OnLatencyReportAvailable, this,
            [this](const ConnectionId &id, const qxray::components::latency::LatencyReport &) {
                if (id == connectionId && connectionId != NullConnectionId)
                {
                    UpdateLatencyDetails();
                    UpdateLatencyDisplay(GetConnectionLatency(connectionId));
                }
            });
    connect(ConnectionManager, &QvConfigHandler::OnBandwidthTestStarted, this, [this](const ConnectionId &id, const QString &direction) {
        if (id != connectionId || connectionId == NullConnectionId)
            return;
        bandwidthInProgressDirection = direction;
        bandwidthInProgressPercent = 0;
        bandwidthInProgressMbps = 0.0;
        UpdateBandwidthDisplay();
    });
    connect(ConnectionManager, &QvConfigHandler::OnBandwidthTestProgress, this,
            [this](const ConnectionId &id, const QString &direction, int percent, double mbps) {
                if (id != connectionId || connectionId == NullConnectionId || direction != bandwidthInProgressDirection)
                    return;
                bandwidthInProgressPercent = percent;
                bandwidthInProgressMbps = mbps;
                UpdateBandwidthDisplay();
            });
    connect(ConnectionManager, &QvConfigHandler::OnBandwidthTestFinished, this,
            [this](const ConnectionId &id, const qxray::components::latency::BandwidthReport &report) {
                if (id != connectionId || connectionId == NullConnectionId)
                    return;
                if (report.direction == bandwidthInProgressDirection)
                    bandwidthInProgressDirection.clear();
                UpdateBandwidthDisplay();
            });
    connect(bandwidthDownloadBtn, &QPushButton::clicked, this, [this]() {
        if (connectionId != NullConnectionId)
            ConnectionManager->StartBandwidthTest(connectionId, QStringLiteral("download"));
    });
    connect(bandwidthUploadBtn, &QPushButton::clicked, this, [this]() {
        if (connectionId != NullConnectionId)
            ConnectionManager->StartBandwidthTest(connectionId, QStringLiteral("upload"));
    });
}

void ConnectionInfoWidget::ShowDetails(const ConnectionGroupPair &_identifier)
{
    this->groupId = _identifier.groupId;
    this->connectionId = _identifier.connectionId;
    bool isConnection = connectionId != NullConnectionId;
    const auto titleMetrics = connNameLabel->fontMetrics();
    //
    editBtn->setEnabled(isConnection);
    editJsonBtn->setEnabled(isConnection);
    connectBtn->setEnabled(isConnection);
    stackedWidget->setCurrentIndex(isConnection ? INDEX_CONNECTION : INDEX_GROUP);
    if (isConnection)
    {
        const auto fullName = GetDisplayName(connectionId);
        connNameLabel->setText(titleMetrics.elidedText(fullName, Qt::ElideRight, 245));
        connNameLabel->setToolTip(fullName);
        const auto connectionRoot = ConnectionManager->GetConnectionRoot(connectionId);
        const bool isComplex = IsComplexConfig(connectionRoot);
        quint64 detailHash = 0;
        detailHash = HashCombine(detailHash, static_cast<quint64>(qHash(connectionId.toString())));
        detailHash = HashCombine(detailHash, static_cast<quint64>(qHash(groupId.toString())));
        detailHash = HashCombine(detailHash, static_cast<quint64>(qHash(fullName)));
        detailHash = HashCombine(detailHash, static_cast<quint64>(qHash(GetDisplayName(groupId))));
        detailHash = HashCombine(detailHash, GlobalConfig.uiConfig.useOldShareLinkFormat ? 1 : 0);
        detailHash = HashJsonObject(connectionRoot, detailHash);
        const bool detailCacheHit = hasConnectionDetailCache && cachedDetailConnectionId == connectionId && cachedDetailGroupId == groupId &&
                                    cachedDetailContentHash == detailHash;
        QString shareLink;
        if (detailCacheHit)
            shareLink = cachedShareLink;
        else
        {
            shareLink = isComplex ? QString(qxray_SERIALIZATION_COMPLEX_CONFIG_PLACEHOLDER) : ConvertConfigToString(_identifier);
            cachedShareLink = shareLink;
            cachedDetailConnectionId = connectionId;
            cachedDetailGroupId = groupId;
            cachedDetailContentHash = detailHash;
            hasConnectionDetailCache = true;
        }
        //
        if (shareLinkTxt->text() != shareLink)
        {
            shareLinkTxt->setText(shareLink);
            shareLinkTxt->setCursorPosition(0);
        }
        protocolLabel->setText(GetConnectionProtocolString(connectionId));
        heroProtocolLabel->setText(protocolLabel->text().toUpper());
        //
        groupLabel->setText(GetDisplayName(groupId, 175));
        const auto connectionInfo = GetConnectionInfo(connectionId);
        addressLabel->setText(connectionInfo.address);
        portLabel->setNum(connectionInfo.port);
        QString endpoint = connectionInfo.address;
        if (!endpoint.isEmpty())
            endpoint += ":";
        endpoint += QSTRN(connectionInfo.port);
        endpointValueLabel->setText(endpoint);
        endpointValueLabel->setToolTip(endpoint);
        UpdateLocalProxy();
        UpdateLatencyDisplay(GetConnectionLatency(connectionId));
        UpdateLatencyDetails();
        UpdateBandwidthDisplay();
        //
        if (!isComplex)
        {
            const int qrSize = qrLabel->width() * devicePixelRatio();
            if (!hasQrCache || cachedQrShareLink != shareLink || cachedQrSize != qrSize)
            {
                qrPixmap = QPixmap::fromImage(EncodeQRCode(shareLink, qrSize));
                cachedQrShareLink = shareLink;
                cachedQrSize = qrSize;
                hasQrCache = true;
            }
            RefreshQrBlur();
        }
        //
        isRealPixmapShown = false;
        qrLabel->setPixmap(isComplex ? QPixmap(":/assets/icons/qxray.png") : qrPixmapBlured);
        qrLabel->setScaledContents(true);
    }
    else
    {
        const auto fullName = GetDisplayName(groupId);
        connNameLabel->setText(titleMetrics.elidedText(fullName, Qt::ElideRight, 245));
        connNameLabel->setToolTip(fullName);
        const auto &groupMetaData = ConnectionManager->GetGroupMetaObject(groupId);
        heroProtocolLabel->setText(groupMetaData.isSubscription ? tr("Subscription") : tr("Connection group"));
        const auto connections = ConnectionManager->GetConnections(groupId);
        endpointValueLabel->setText(groupMetaData.isSubscription ? groupMetaData.subscriptionOption.address : tr("Local group"));
        endpointValueLabel->setToolTip(endpointValueLabel->text());
        UpdateLocalProxy();
        latencyValueLabel->setText(QString("%1 %2").arg(connections.count()).arg(connections.count() == 1 ? tr("connection") : tr("connections")));
        latencyValueLabel->setProperty("quality", "good");
        latencyValueLabel->style()->unpolish(latencyValueLabel);
        latencyValueLabel->style()->polish(latencyValueLabel);
        bandwidthInProgressDirection.clear();
        UpdateLatencyDetails();
        UpdateBandwidthDisplay();
        groupNameLabel->setText(fullName);
        quint64 groupHash = 0;
        groupHash = HashCombine(groupHash, static_cast<quint64>(qHash(groupId.toString())));
        groupHash = HashCombine(groupHash, static_cast<quint64>(qHash(fullName)));
        groupHash = HashCombine(groupHash, GlobalConfig.uiConfig.useOldShareLinkFormat ? 1 : 0);
        for (const auto &connection : connections)
        {
            groupHash = HashCombine(groupHash, static_cast<quint64>(qHash(connection.toString())));
            groupHash = HashCombine(groupHash, static_cast<quint64>(qHash(GetDisplayName(connection))));
            groupHash = HashJsonObject(ConnectionManager->GetConnectionRoot(connection), groupHash);
        }
        QString groupShareText;
        if (hasGroupShareCache && cachedGroupShareId == groupId && cachedGroupShareHash == groupHash)
            groupShareText = cachedGroupShareText;
        else
        {
            QStringList shareLinks;
            for (const auto &connection : connections)
                shareLinks << ConvertConfigToString({ connection, groupId }, !GlobalConfig.uiConfig.useOldShareLinkFormat);
            auto complexCount = shareLinks.removeAll(qxray_SERIALIZATION_COMPLEX_CONFIG_PLACEHOLDER);
            complexCount += shareLinks.removeAll("");
            if (complexCount > 0)
                shareLinks << "# " + tr("(Ignored %n complex config(s))", "", complexCount);
            groupShareText = shareLinks.join(NEWLINE);
            cachedGroupShareText = groupShareText;
            cachedGroupShareId = groupId;
            cachedGroupShareHash = groupHash;
            hasGroupShareCache = true;
        }
        //
        if (groupShareTxt->toPlainText() != groupShareText)
            groupShareTxt->setPlainText(groupShareText);
        const auto subscriptionText = groupMetaData.isSubscription ? groupMetaData.subscriptionOption.address : tr("Not a subscription");
        if (groupSubsLinkTxt->text() != subscriptionText)
            groupSubsLinkTxt->setText(subscriptionText);
    }
    UpdateHeroState();
}

void ConnectionInfoWidget::UpdateHeroState()
{
    if (!statusPill || !connectBtn)
        return;
    const bool isConnection = connectionId != NullConnectionId;
    const bool connected = isConnection && ConnectionManager->IsConnected({ connectionId, groupId });
    const QString state = !isConnection ? "group" : connected ? "connected" : "offline";
    statusPill->setProperty("state", state);
    statusPill->setText(!isConnection ? tr("Group") : connected ? "● " + tr("Connected") : tr("Not connected"));
    connectBtn->setProperty("tone", connected ? "outline" : "primary");
    connectBtn->setText(connected ? tr("Disconnect") : tr("Connect"));
    const bool active = PineJade::isActive();
    const auto &p = PineJade::palette(PineJade::isDark());
    const QString iconName = connected ? "stop" : "start";
    if (active)
    {
        const QColor tint = !isConnection ? p.textDisabled : connected ? p.textPrimary : p.onAccent;
        connectBtn->setIcon(PineJade::tintedIcon(iconName, tint));
    }
    else
    {
        connectBtn->setIcon(QIcon(qxray_COLORSCHEME_FILE(iconName)));
    }
    connectBtn->setEnabled(isConnection);
    if (heroProtocolLabel)
        heroProtocolLabel->setVisible(!heroProtocolLabel->text().trimmed().isEmpty());
    for (auto *widget : { static_cast<QWidget *>(statusPill), static_cast<QWidget *>(connectBtn) })
    {
        widget->style()->unpolish(widget);
        widget->style()->polish(widget);
        widget->updateGeometry();
        widget->update();
    }
}

void ConnectionInfoWidget::UpdateLatencyDisplay(int latency)
{
    if (!latencyValueLabel)
        return;
    QString text;
    QString quality = "muted";
        if (latency == LATENCY_TEST_VALUE_NODATA)
        text = tr("Not tested");
    else if (latency == LATENCY_TEST_VALUE_ERROR)
        text = tr("Error");
    else if (latency == LATENCY_TEST_VALUE_UNSUPPORTED)
        text = tr("Unsupported");
    else
    {
        text = QSTRN(latency) + " ms";
        quality = latency <= 200 ? "good" : "fair";
    }
    if (latencyValueLabel->text() == text && latencyValueLabel->property("quality").toString() == quality)
        return;
    latencyValueLabel->setText(text);
    if (latency == LATENCY_TEST_VALUE_ERROR && connectionId != NullConnectionId)
    {
        const auto report = ConnectionManager->GetLatencyReport(connectionId);
        latencyValueLabel->setToolTip(report.total > 0 ? report.tooltipText() : QString());
    }
    else if (connectionId != NullConnectionId && latency != LATENCY_TEST_VALUE_UNSUPPORTED && latency != LATENCY_TEST_VALUE_ERROR)
    {
        const auto report = ConnectionManager->GetLatencyReport(connectionId);
        latencyValueLabel->setToolTip(report.total > 0 ? report.tooltipText() : QString());
    }
    else
    {
        latencyValueLabel->setToolTip({});
    }
    latencyValueLabel->setProperty("quality", quality);
    latencyValueLabel->style()->unpolish(latencyValueLabel);
    latencyValueLabel->style()->polish(latencyValueLabel);
    latencyValueLabel->update();
}

void ConnectionInfoWidget::UpdateLocalProxy()
{
    if (!localProxyValueLabel)
        return;
    const auto &inbound = GlobalConfig.inboundConfig;
    QString proxy;
    if (inbound.useSocks)
        proxy = QString("%1:%2").arg(inbound.socksSettings.localIP).arg(inbound.socksSettings.port);
    else if (inbound.useHTTP)
        proxy = QString("%1:%2").arg(inbound.listenip).arg(inbound.httpSettings.port);
    else
        proxy = tr("Not enabled");
    localProxyValueLabel->setText(proxy);
}

void ConnectionInfoWidget::UpdateLatencyDetails()
{
    if (!latencyDetailsLabel || !latencyTrendLabel)
        return;
    if (connectionId == NullConnectionId || !ConnectionManager->IsValidId(connectionId))
    {
        latencyDetailsLabel->setText(tr("Select a connection to inspect latency diagnostics."));
        latencyTrendLabel->setText(tr("Trend: no connection history"));
        latencyValueLabel->setToolTip({});
        return;
    }
    const auto report = ConnectionManager->GetLatencyReport(connectionId);
    if (report.total <= 0)
    {
        latencyDetailsLabel->setText(report.errorMessage.isEmpty() ? tr("No latency report yet.")
                                                                   : tr("Last probe produced no valid samples: %1").arg(report.errorMessage));
    }
    else
    {
        QStringList lines;
        lines << tr("Method %1 · transport %2 · health %3 (%4/100)")
                     .arg(report.method.isEmpty() ? tr("unknown") : report.method,
                          report.transport.isEmpty() ? tr("unknown") : report.transport,
                          report.healthStatus())
                     .arg(report.healthScore);
        lines << tr("avg %1 ms · median %2 ms · p95 %3 ms · jitter %4 ms · loss %5%")
                     .arg(report.avg)
                     .arg(report.median)
                     .arg(report.p95)
                     .arg(report.jitter)
                     .arg(QString::number(report.lossPercent, 'f', 1));
        if (report.coldMs >= 0 || report.warmAvgMs >= 0)
            lines << tr("cold %1 ms · warm avg %2 ms").arg(report.coldMs).arg(report.warmAvgMs);
        if (report.localMtu > 0)
            lines << tr("Local MTU %1 · recommended UDP payload %2 bytes")
                         .arg(report.localMtu)
                         .arg(qxray::components::latency::LatencyReport::recommendedUdpPayload(report.localMtu, report.transport));
        const auto diagnosis = report.diagnosisText();
        if (!diagnosis.isEmpty())
            lines << diagnosis;
        latencyDetailsLabel->setText(lines.join(QLatin1Char('\n')));
        latencyValueLabel->setToolTip(report.tooltipText());
    }
    const auto trend = ConnectionManager->GetLatencyTrend(connectionId);
    latencyTrendLabel->setText(trend.text());
    latencyTrendLabel->setToolTip(tr("Latency history is kept per connection (last 20 reports)."));
}

void ConnectionInfoWidget::UpdateBandwidthDisplay()
{
    if (!bandwidthSummaryLabel || !bandwidthDownloadBtn || !bandwidthUploadBtn)
        return;
    const bool isConnection = connectionId != NullConnectionId && ConnectionManager->IsValidId(connectionId);
    const bool busy = !bandwidthInProgressDirection.isEmpty();
    bandwidthDownloadBtn->setEnabled(isConnection && !busy);
    bandwidthUploadBtn->setEnabled(isConnection && !busy);
    if (!isConnection)
    {
        bandwidthSummaryLabel->setText(tr("Speed test not available for groups."));
        return;
    }
    if (busy)
    {
        bandwidthSummaryLabel->setText(tr("Testing %1… %2% (%3 Mbps) · latency results are kept separate")
                                           .arg(bandwidthInProgressDirection)
                                           .arg(bandwidthInProgressPercent)
                                           .arg(QString::number(bandwidthInProgressMbps, 'f', 1)));
        return;
    }
    const auto report = ConnectionManager->GetBandwidthReport(connectionId);
    if (report.direction.isEmpty() && report.timestampMs == 0 && report.errorMessage.isEmpty())
    {
        bandwidthSummaryLabel->setText(tr("Speed test not run (uses an isolated forced-route Xray probe core; does not change latency history)."));
        return;
    }
    bandwidthSummaryLabel->setText(report.summaryText() +
                                   (report.routeVerified ? tr(" · route verified") : QString()));
}

void ConnectionInfoWidget::RefreshQrBlur()
{
    const bool isDarkTheme = GlobalConfig.uiConfig.useDarkTheme;
    const QString blurKey = cachedQrShareLink + QLatin1Char('|') + QString::number(cachedQrSize) + QLatin1Char('|') +
                            (isDarkTheme ? QStringLiteral("dark") : QStringLiteral("light"));
    if (cachedQrBlurKey == blurKey)
        return;
    qrPixmapBlured = BlurImage(ColorizeImage(qrPixmap, isDarkTheme ? QColor(Qt::black) : QColor(Qt::white), 0.7), 35);
    cachedQrBlurKey = blurKey;
}

void ConnectionInfoWidget::ScheduleGroupDetailsRefresh()
{
    if (!groupDetailsRefreshTimer)
    {
        RefreshSelectedGroupDetails();
        return;
    }
    groupDetailsRefreshTimer->start();
}

void ConnectionInfoWidget::RefreshSelectedGroupDetails()
{
    if (connectionId == NullConnectionId && groupId != NullGroupId && ConnectionManager->IsValidId(groupId))
        ShowDetails({ NullConnectionId, groupId });
}

ConnectionInfoWidget::~ConnectionInfoWidget()
{
}

void ConnectionInfoWidget::OnConnectionModified(const ConnectionId &id)
{
    if (connectionId != NullConnectionId)
    {
        if (id == connectionId)
            ShowDetails({ id, groupId });
        return;
    }
    if (groupId != NullGroupId && ConnectionManager->IsValidId(groupId) && ConnectionManager->GetConnections(groupId).contains(id))
        ScheduleGroupDetailsRefresh();
}

void ConnectionInfoWidget::OnConnectionModified_Pair(const ConnectionGroupPair &id)
{
    if (id.connectionId == this->connectionId && id.groupId == this->groupId)
        ShowDetails(id);
    else if (connectionId == NullConnectionId && groupId != NullGroupId && id.groupId == groupId)
        ScheduleGroupDetailsRefresh();
}
void ConnectionInfoWidget::OnGroupRenamed(const GroupId &id, const QString &oldName, const QString &newName)
{
    Q_UNUSED(oldName)
    if (this->groupId != id)
        return;
    // ConfigHandler emits OnGroupRenamed before committing the new display
    // name. Show the new name right away, then refresh once the handler has
    // updated the group so cached share links use the committed metadata.
    if (connectionId == NullConnectionId)
    {
        const auto titleMetrics = connNameLabel->fontMetrics();
        connNameLabel->setText(titleMetrics.elidedText(newName, Qt::ElideRight, 245));
        connNameLabel->setToolTip(newName);
        groupNameLabel->setText(newName);
    }
    else
    {
        groupNameLabel->setText(newName);
        groupLabel->setText(newName);
    }
    QTimer::singleShot(0, this, [this, id]() {
        if (this->groupId == id)
            ShowDetails({ this->connectionId, id });
    });
}

void ConnectionInfoWidget::on_connectBtn_clicked()
{
    if (ConnectionManager->IsConnected({ connectionId, groupId }))
    {
        ConnectionManager->StopConnection();
    }
    else
    {
        ConnectionManager->StartConnection({ connectionId, groupId });
    }
}

void ConnectionInfoWidget::on_editBtn_clicked()
{
    emit OnEditRequested(connectionId);
}

void ConnectionInfoWidget::on_editJsonBtn_clicked()
{
    emit OnJsonEditRequested(connectionId);
}

void ConnectionInfoWidget::on_deleteBtn_clicked()
{
    if (QvMessageBoxAsk(this, tr("Delete an item"), tr("Are you sure to delete the current item?")) == Yes)
    {
        if (connectionId != NullConnectionId)
        {
            ConnectionManager->RemoveConnectionFromGroup(connectionId, groupId);
        }
        else
        {
            ConnectionManager->DeleteGroup(groupId);
        }
    }
}

bool ConnectionInfoWidget::eventFilter(QObject *object, QEvent *event)
{
    if (shareLinkTxt->underMouse() && event->type() == QEvent::MouseButtonRelease)
    {
        if (!shareLinkTxt->hasSelectedText())
            shareLinkTxt->selectAll();
    }
    else if (groupSubsLinkTxt->underMouse() && event->type() == QEvent::MouseButtonRelease)
    {
        if (!groupSubsLinkTxt->hasSelectedText())
            groupSubsLinkTxt->selectAll();
    }
    else if (qrLabel->underMouse() && event->type() == QEvent::MouseButtonRelease)
    {
        qrLabel->setPixmap(IsComplexConfig(connectionId) ? QPixmap(":/assets/icons/qxray.png") : (isRealPixmapShown ? qrPixmapBlured : qrPixmap));
        isRealPixmapShown = !isRealPixmapShown;
    }

    return QWidget::eventFilter(object, event);
}

void ConnectionInfoWidget::OnConnected(const ConnectionGroupPair &id)
{
    if (id == ConnectionGroupPair{ connectionId, groupId })
    {
        UpdateHeroState();
    }
}

void ConnectionInfoWidget::OnDisConnected(const ConnectionGroupPair &id)
{
    if (id == ConnectionGroupPair{ connectionId, groupId })
    {
        UpdateHeroState();
    }
}

void ConnectionInfoWidget::on_latencyBtn_clicked()
{
    if (connectionId != NullConnectionId)
    {
        ConnectionManager->StartLatencyTest(connectionId);
    }
    else
    {
        ConnectionManager->StartLatencyTest(groupId);
    }
}
