#include "ConnectionItemWidget.hpp"

#include "core/handler/ConfigHandler.hpp"
#include "ui/widgets/common/WidgetUIBase.hpp"
#include "utils/QvHelpers.hpp"

#include <QCoreApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QStyle>

#define QV_MODULE_NAME "ConnectionItemWidget"

namespace
{
    QString UnsupportedLatencyTooltip()
    {
        return QCoreApplication::translate("ConnectionItemWidget",
                                           "Hysteria uses UDP/QUIC, so a direct TCP or ICMP latency test cannot reach it. Connect this profile "
                                           "first, then run Real Latency Test.");
    }
} // namespace

ConnectionItemWidget::ConnectionItemWidget(QWidget *parent) : QWidget(parent), connectionId(NullConnectionId), groupId(NullGroupId)
{
    setupUi(this);
    // Connection rows are index widgets: paint their own rounded selection
    // surface instead of relying on QTreeView's full-width highlight.
    setAttribute(Qt::WA_StyledBackground, true);
    setProperty("rowKind", "connection");
    setProperty("selected", false);
    setProperty("connected", false);
    // QLabel defaults to a tight single line. Give the two-line connection
    // title and data enough vertical room so CJK glyphs are never clipped.
    verticalLayout_2->setContentsMargins(0, 0, 0, 0);
    verticalLayout_2->setSpacing(1);
    horizontalLayout->setSpacing(8);
    horizontalLayout_2->setContentsMargins(0, 0, 0, 0);
    horizontalLayout_2->setSpacing(8);
    connNameLabel->setMinimumHeight(20);
    latencyLabel->setMinimumHeight(20);
    connTypeLabel->setMinimumHeight(14);
    dataLabel->setMinimumHeight(14);
    horizontalLayout_4->setContentsMargins(12, 5, 12, 5);
    horizontalLayout_4->setSpacing(0);
    horizontalLayout_4->setAlignment(Qt::AlignVCenter);
    connect(ConnectionManager, &QvConfigHandler::OnConnected, this, &ConnectionItemWidget::OnConnected);
    connect(ConnectionManager, &QvConfigHandler::OnDisconnected, this, &ConnectionItemWidget::OnDisConnected);
    connect(ConnectionManager, &QvConfigHandler::OnStatsAvailable, this, &ConnectionItemWidget::OnConnectionStatsArrived);
    connect(ConnectionManager, &QvConfigHandler::OnLatencyTestStarted, this, &ConnectionItemWidget::OnLatencyTestStart);
    connect(ConnectionManager, &QvConfigHandler::OnLatencyTestFinished, this, &ConnectionItemWidget::OnLatencyTestFinished);
}

ConnectionItemWidget::ConnectionItemWidget(const ConnectionGroupPair &id, QWidget *parent) : ConnectionItemWidget(parent)
{
    connectionId = id.connectionId;
    groupId = id.groupId;
    originalItemName = GetDisplayName(id.connectionId);
    lowerConnectionName = originalItemName.toLower();
    lowerGroupName = GetDisplayName(groupId).toLower();
    //
    indentSpacer->changeSize(8, 0, QSizePolicy::Fixed, QSizePolicy::Minimum);
    setObjectName("ConnectionWidget");
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setMinimumHeight(56);
    setMaximumHeight(56);
    //
    auto latency = GetConnectionLatency(id.connectionId);
    if (latency == LATENCY_TEST_VALUE_NODATA)
    {
        latencyLabel->setText(tr("Not Tested"));
    }
    else if (latency == LATENCY_TEST_VALUE_ERROR)
    {
        latencyLabel->setText(tr("Error"));
    }
    else if (latency == LATENCY_TEST_VALUE_UNSUPPORTED)
    {
        latencyLabel->setText(tr("Unsupported"));
        latencyLabel->setToolTip(UnsupportedLatencyTooltip());
    }
    else
    {
        latencyLabel->setText(QSTRN(latency) + " ms");
    }
    //
    connTypeLabel->setText(GetConnectionProtocolString(id.connectionId).toUpper());
    auto [uplink, downlink] = GetConnectionUsageAmount(connectionId);
    dataLabel->setText(FormatBytes(uplink) + " / " + FormatBytes(downlink));
    //
    if (ConnectionManager->IsConnected(id))
    {
        setProperty("connected", true);
        emit RequestWidgetFocus(this);
    }
    // Fake trigger
    OnConnectionItemRenamed(id.connectionId, "", originalItemName);
    connect(ConnectionManager, &QvConfigHandler::OnConnectionRenamed, this, &ConnectionItemWidget::OnConnectionItemRenamed);
    connect(ConnectionManager, &QvConfigHandler::OnGroupRenamed, this, [this](const GroupId &id, const QString &, const QString &newName) {
        if (id == groupId)
            lowerGroupName = newName.toLower();
    });
    //
    // Rename events
    connect(renameTxt, &QLineEdit::returnPressed, this, &ConnectionItemWidget::on_doRenameBtn_clicked);
    connect(ConnectionManager, &QvConfigHandler::OnConnectionModified, this, &ConnectionItemWidget::OnConnectionModified);
}

// ======================================= Initialisation for root nodes.
ConnectionItemWidget::ConnectionItemWidget(const GroupId &id, QWidget *parent) : ConnectionItemWidget(parent)
{
    layout()->removeWidget(connTypeLabel);
    layout()->removeWidget(dataLabel);
    delete connTypeLabel;
    delete dataLabel;
    //
    delete doRenameBtn;
    delete renameTxt;
    //
    // Group headers have their own hierarchy: disclosure arrow, folder mark,
    // name, then a quiet count badge aligned to the trailing edge.
    setProperty("rowKind", "group");
    groupStateLabel->setParent(this);
    horizontalLayout_4->removeWidget(groupStateLabel);
    horizontalLayout_4->insertWidget(0, groupStateLabel);
    horizontalLayout_4->setContentsMargins(8, 4, 8, 4);
    horizontalLayout_4->setSpacing(6);
    indentSpacer->changeSize(0, 0, QSizePolicy::Fixed, QSizePolicy::Minimum);
    groupFolderLabel = new QLabel(this);
    groupFolderLabel->setObjectName("groupFolderLabel");
    groupFolderLabel->setFixedSize(18, 18);
    groupFolderLabel->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    groupFolderLabel->setPixmap(QIcon(qxray_COLORSCHEME_FILE("folder")).pixmap(18, 18));
    horizontalLayout_4->insertWidget(1, groupFolderLabel);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setMinimumHeight(40);
    setMaximumHeight(40);
    //
    groupId = id;
    originalItemName = GetDisplayName(id);
    lowerGroupName = originalItemName.toLower();
    RecalculateConnectionsCount();
    //
    OnGroupItemRenamed(id, "", originalItemName);
    connect(ConnectionManager, &QvConfigHandler::OnConnectionCreated, this, &ConnectionItemWidget::RecalculateConnectionsCount);
    connect(ConnectionManager, &QvConfigHandler::OnConnectionModified, this, &ConnectionItemWidget::RecalculateConnectionsCount);
    connect(ConnectionManager, &QvConfigHandler::OnConnectionLinkedWithGroup, this, &ConnectionItemWidget::RecalculateConnectionsCount);
    connect(ConnectionManager, &QvConfigHandler::OnSubscriptionAsyncUpdateFinished, this, &ConnectionItemWidget::RecalculateConnectionsCount);
    connect(ConnectionManager, &QvConfigHandler::OnConnectionRemovedFromGroup, this, &ConnectionItemWidget::RecalculateConnectionsCount);
    //
    connect(ConnectionManager, &QvConfigHandler::OnGroupRenamed, this, &ConnectionItemWidget::OnGroupItemRenamed);
    // The whole group title is a click target. Let the title widget receive
    // clicks even when the pointer is over one of its labels.
    stackedWidget->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    groupStateLabel->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    setCursor(Qt::PointingHandCursor);
    SetGroupExpanded(true);
}

void ConnectionItemWidget::BeginConnection()
{
    if (IsConnection())
    {
        ConnectionManager->StartConnection({ connectionId, groupId });
    }
    else
    {
        LOG("Trying to start a non-connection entry, this call is illegal.");
    }
}

bool ConnectionItemWidget::NameMatched(const QString &arg) const
{
    return NameMatchedLower(arg.toLower());
}

bool ConnectionItemWidget::NameMatchedLower(const QString &searchString) const
{
    if (IsConnection())
    {
        return lowerGroupName.contains(searchString) || lowerConnectionName.contains(searchString);
    }
    return lowerGroupName.contains(searchString);
}

void ConnectionItemWidget::SetGroupExpanded(bool expanded)
{
    if (IsConnection())
        return;
    if (groupExpanded == expanded && groupStateIconInitialized)
        return;
    groupExpanded = expanded;
    groupStateIconInitialized = true;
    RefreshGroupStateIcon();
}

void ConnectionItemWidget::RefreshGroupStateIcon()
{
    if (IsConnection())
        return;
    groupStateIconInitialized = true;
    const auto iconName = groupExpanded ? QStringLiteral("arrow-down") : QStringLiteral("arrow-right");
    groupStateLabel->setPixmap(QIcon(qxray_COLORSCHEME_FILE(iconName)).pixmap(16, 16));
    groupStateLabel->setToolTip(groupExpanded ? tr("Collapse group") : tr("Expand group"));
    groupStateLabel->setVisible(true);
}

void ConnectionItemWidget::SetSelected(bool selected)
{
    if (!IsConnection())
        selected = false;
    if (rowSelected == selected)
        return;
    rowSelected = selected;
    setProperty("selected", rowSelected);
    RefreshStyle();
}

void ConnectionItemWidget::RefreshStyle()
{
    style()->unpolish(this);
    style()->polish(this);
    update();
    for (auto *child : findChildren<QWidget *>())
    {
        child->style()->unpolish(child);
        child->style()->polish(child);
        child->update();
    }
}

void ConnectionItemWidget::RefreshTheme()
{
    if (groupFolderLabel)
        groupFolderLabel->setPixmap(QIcon(qxray_COLORSCHEME_FILE("folder")).pixmap(18, 18));
    if (IsGroup())
        RefreshGroupStateIcon();
    RefreshStyle();
}

void ConnectionItemWidget::mousePressEvent(QMouseEvent *event)
{
    if (IsGroup() && event->button() == Qt::LeftButton)
    {
        event->accept();
        emit ToggleGroupRequested(groupId);
        return;
    }
    QWidget::mousePressEvent(event);
}

void ConnectionItemWidget::mouseReleaseEvent(QMouseEvent *event)
{
    if (IsGroup() && event->button() == Qt::LeftButton)
    {
        event->accept();
        return;
    }
    QWidget::mouseReleaseEvent(event);
}

void ConnectionItemWidget::mouseDoubleClickEvent(QMouseEvent *event)
{
    if (IsGroup() && event->button() == Qt::LeftButton)
    {
        // The first press already toggled the group; do not toggle back.
        event->accept();
        return;
    }
    QWidget::mouseDoubleClickEvent(event);
}

void ConnectionItemWidget::RecalculateConnectionsCount()
{
    auto connectionCount = ConnectionManager->GetConnections(groupId).count();
    latencyLabel->setText(QSTRN(connectionCount) + " " + (connectionCount < 2 ? tr("connection") : tr("connections")));
    OnGroupItemRenamed(groupId, "", originalItemName);
}

void ConnectionItemWidget::OnConnected(const ConnectionGroupPair &id)
{
    if (id == ConnectionGroupPair{ connectionId, groupId })
    {
        setProperty("connected", true);
        connNameLabel->setText("● " + originalItemName);
        RefreshStyle();
        DEBUG("ConnectionItemWidgetOnConnected signal received for: " + id.connectionId.toString());
        emit RequestWidgetFocus(this);
    }
}

void ConnectionItemWidget::OnDisConnected(const ConnectionGroupPair &id)
{
    if (id == ConnectionGroupPair{ connectionId, groupId })
    {
        setProperty("connected", false);
        connNameLabel->setText(originalItemName);
        RefreshStyle();
    }
}

void ConnectionItemWidget::OnConnectionStatsArrived(const ConnectionGroupPair &id, const QMap<StatisticsType, QvStatsSpeedData> &data)
{
    if (id.connectionId == connectionId)
    {
        const auto text = FormatBytes(data[CurrentStatAPIType].second.first) + " / " + FormatBytes(data[CurrentStatAPIType].second.second);
        if (dataLabel->text() != text)
            dataLabel->setText(text);
    }
}

void ConnectionItemWidget::OnConnectionModified(const ConnectionId &id)
{
    if (connectionId == id)
        connTypeLabel->setText(GetConnectionProtocolString(id).toUpper());
}

void ConnectionItemWidget::OnLatencyTestStart(const ConnectionId &id)
{
    if (id == connectionId)
    {
        latencyLabel->setText(tr("Testing..."));
        latencyLabel->setToolTip({});
    }
}
void ConnectionItemWidget::OnLatencyTestFinished(const ConnectionId &id, const int average)
{
    if (id == connectionId)
    {
        if (average == LATENCY_TEST_VALUE_UNSUPPORTED)
        {
            latencyLabel->setText(tr("Unsupported"));
            latencyLabel->setToolTip(UnsupportedLatencyTooltip());
        }
        else
        {
            latencyLabel->setText(average == LATENCY_TEST_VALUE_ERROR ? tr("Error") : QSTRN(average) + tr("ms"));
            const auto report = ConnectionManager->GetLatencyReport(id);
            latencyLabel->setToolTip(report.total > 0 ? report.tooltipText() : QString());
        }
    }
}

void ConnectionItemWidget::CancelRename()
{
    stackedWidget->setCurrentIndex(0);
}

void ConnectionItemWidget::BeginRename()
{
    if (IsConnection())
    {
        stackedWidget->setCurrentIndex(1);
        renameTxt->setText(originalItemName);
        renameTxt->setFocus();
        renameTxt->selectAll();
    }
}

ConnectionItemWidget::~ConnectionItemWidget()
{
}

void ConnectionItemWidget::on_doRenameBtn_clicked()
{
    if (renameTxt->text().isEmpty())
        return;
    if (connectionId == NullConnectionId)
        ConnectionManager->RenameGroup(groupId, renameTxt->text());
    else
        ConnectionManager->RenameConnection(connectionId, renameTxt->text());
    stackedWidget->setCurrentIndex(0);
}

void ConnectionItemWidget::OnConnectionItemRenamed(const ConnectionId &id, const QString &, const QString &newName)
{
    if (id == connectionId)
    {
        connNameLabel->setText((ConnectionManager->IsConnected({ connectionId, groupId }) ? "● " : "") + newName);
        originalItemName = newName;
        lowerConnectionName = newName.toLower();
        const auto conn = ConnectionManager->GetConnectionMetaObject(connectionId);
        this->setToolTip(newName +                                                             //
                         NEWLINE + tr("Last Connected: ") + timeToString(conn.lastConnected) + //
                         NEWLINE + tr("Last Updated: ") + timeToString(conn.lastUpdatedDate));
    }
}

void ConnectionItemWidget::OnGroupItemRenamed(const GroupId &id, const QString &, const QString &newName)
{
    if (id == groupId)
    {
        originalItemName = newName;
        lowerGroupName = newName.toLower();
        connNameLabel->setText(newName);
        const auto grp = ConnectionManager->GetGroupMetaObject(id);
        this->setToolTip(newName + NEWLINE +                                          //
                         (grp.isSubscription ? (tr("Subscription") + NEWLINE) : "") + //
                         tr("Last Updated: ") + timeToString(grp.lastUpdatedDate));
    }
}
