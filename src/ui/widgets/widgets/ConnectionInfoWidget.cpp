#include "ConnectionInfoWidget.hpp"

#include "core/CoreUtils.hpp"
#include "core/connection/Serialization.hpp"
#include "ui/common/QRCodeHelper.hpp"
#include "ui/widgets/common/WidgetUIBase.hpp"
#include "ui/widgets/styles/PineJadeTheme.hpp"
#include "utils/QvHelpers.hpp"

#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QStyle>
#include <QToolButton>
#include <QVBoxLayout>

constexpr auto INDEX_CONNECTION = 0;
constexpr auto INDEX_GROUP = 1;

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
    latencyBtn->setIcon(QIcon(QV2RAY_COLORSCHEME_FILE("ping_gauge")));
    deleteBtn->setIcon(QIcon(QV2RAY_COLORSCHEME_FILE("ashbin")));
    editBtn->setIcon(QIcon(QV2RAY_COLORSCHEME_FILE("edit")));
    editJsonBtn->setIcon(QIcon(QV2RAY_COLORSCHEME_FILE("code")));
    if (heroIcon)
        heroIcon->setPixmap(QIcon(QV2RAY_COLORSCHEME_FILE("globe")).pixmap(26, 26));
    //
    auto isDarkTheme = GlobalConfig.uiConfig.useDarkTheme;
    qrPixmapBlured = BlurImage(ColorizeImage(qrPixmap, isDarkTheme ? QColor(Qt::black) : QColor(Qt::white), 0.7), 35);
    qrLabel->setPixmap(IsComplexConfig(connectionId) ? QPixmap(":/assets/icons/qv2ray.png") : (isRealPixmapShown ? qrPixmap : qrPixmapBlured));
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
    detailsLayout->addWidget(stackedWidget);
    root->addSpacing(10);
    root->addWidget(detailsPanel);
    detailsPanel->setVisible(false);
    UpdateLocalProxy();
    //
    QvMessageBusConnect(ConnectionInfoWidget);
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
    connect(ConnectionManager, &QvConfigHandler::OnConnectionModified, this, &ConnectionInfoWidget::OnConnectionModified);
    connect(ConnectionManager, &QvConfigHandler::OnConnectionLinkedWithGroup, this, &ConnectionInfoWidget::OnConnectionModified_Pair);
    connect(ConnectionManager, &QvConfigHandler::OnConnectionRemovedFromGroup, this, &ConnectionInfoWidget::OnConnectionModified_Pair);
    connect(ConnectionManager, &QvConfigHandler::OnLatencyTestStarted, this, [this](const ConnectionId &id) {
        if (id != connectionId || connectionId == NullConnectionId)
            return;
        latencyValueLabel->setText(tr("Testing..."));
        latencyValueLabel->setProperty("quality", "muted");
        latencyValueLabel->style()->unpolish(latencyValueLabel);
        latencyValueLabel->style()->polish(latencyValueLabel);
    });
    connect(ConnectionManager, &QvConfigHandler::OnLatencyTestFinished, this, [this](const ConnectionId &id, const int average) {
        if (id == connectionId && connectionId != NullConnectionId)
            UpdateLatencyDisplay(average);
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
        auto shareLink = ConvertConfigToString(_identifier);
        //
        shareLinkTxt->setText(shareLink);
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
        //
        shareLinkTxt->setCursorPosition(0);
        auto isDarkTheme = GlobalConfig.uiConfig.useDarkTheme;
        qrPixmap = QPixmap::fromImage(EncodeQRCode(shareLink, qrLabel->width() * devicePixelRatio()));
        //
        qrPixmapBlured = BlurImage(ColorizeImage(qrPixmap, isDarkTheme ? QColor(Qt::black) : QColor(Qt::white), 0.7), 35);
        //
        isRealPixmapShown = false;
        qrLabel->setPixmap(IsComplexConfig(connectionId) ? QPixmap(":/assets/icons/qv2ray.png") : qrPixmapBlured);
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
        groupNameLabel->setText(GetDisplayName(groupId));
        QStringList shareLinks;
        for (const auto &connection : ConnectionManager->GetConnections(groupId))
        {
            shareLinks << ConvertConfigToString({ connection, groupId }, !GlobalConfig.uiConfig.useOldShareLinkFormat);
        }
        //
        auto complexCount = shareLinks.removeAll(QV2RAY_SERIALIZATION_COMPLEX_CONFIG_PLACEHOLDER);
        complexCount += shareLinks.removeAll("");
        if (complexCount > 0)
        {
            shareLinks << "# " + tr("(Ignored %n complex config(s))", "", complexCount);
        }
        //
        groupShareTxt->setPlainText(shareLinks.join(NEWLINE));
        groupSubsLinkTxt->setText(groupMetaData.isSubscription ? groupMetaData.subscriptionOption.address : tr("Not a subscription"));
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
        connectBtn->setIcon(QIcon(QV2RAY_COLORSCHEME_FILE(iconName)));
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
    latencyValueLabel->setText(text);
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

ConnectionInfoWidget::~ConnectionInfoWidget()
{
}

void ConnectionInfoWidget::OnConnectionModified(const ConnectionId &id)
{
    if (id == this->connectionId)
        ShowDetails({ id, groupId });
}

void ConnectionInfoWidget::OnConnectionModified_Pair(const ConnectionGroupPair &id)
{
    if (id.connectionId == this->connectionId && id.groupId == this->groupId)
        ShowDetails(id);
}
void ConnectionInfoWidget::OnGroupRenamed(const GroupId &id, const QString &oldName, const QString &newName)
{
    Q_UNUSED(oldName)
    if (this->groupId == id)
    {
        if (connectionId == NullConnectionId)
            ShowDetails({ NullConnectionId, id });
        else
        {
            groupNameLabel->setText(newName);
            groupLabel->setText(newName);
        }
    }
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
        qrLabel->setPixmap(IsComplexConfig(connectionId) ? QPixmap(":/assets/icons/qv2ray.png") : (isRealPixmapShown ? qrPixmapBlured : qrPixmap));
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
