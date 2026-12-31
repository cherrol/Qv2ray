#include "ConnectionItemWidget.hpp"

#include "core/handler/ConfigHandler.hpp"
#include "ui/widgets/common/WidgetUIBase.hpp"
#include "utils/QvHelpers.hpp"

#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QStyle>

#define QV_MODULE_NAME "ConnectionItemWidget"

ConnectionItemWidget::ConnectionItemWidget(QWidget *parent) : QWidget(parent), connectionId(NullConnectionId), groupId(NullGroupId)
{
    setupUi(this);
    // A widget is needed only for a group header or the active rename editor.
    setAttribute(Qt::WA_StyledBackground, true);
    setProperty("rowKind", "connection");
    setProperty("selected", false);
    setProperty("connected", false);
    // Preserve enough vertical room for CJK glyphs in group headers.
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
}

ConnectionItemWidget::ConnectionItemWidget(const ConnectionGroupPair &id, QWidget *parent) : ConnectionItemWidget(parent)
{
    connectionId = id.connectionId;
    groupId = id.groupId;
    originalItemName = GetDisplayName(id.connectionId);
    setFixedHeight(56);
    setProperty("selected", true);
    stackedWidget->setCurrentIndex(1);
    // Rename events
    connect(renameTxt, &QLineEdit::returnPressed, this, &ConnectionItemWidget::on_doRenameBtn_clicked);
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
    RecalculateConnectionsCount();
    //
    connect(ConnectionManager, &QvConfigHandler::OnGroupRenamed, this, &ConnectionItemWidget::OnGroupItemRenamed);
    // The whole group title is a click target. Let the title widget receive
    // clicks even when the pointer is over one of its labels.
    stackedWidget->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    groupStateLabel->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    setCursor(Qt::PointingHandCursor);
    SetGroupExpanded(true);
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

void ConnectionItemWidget::CancelRename()
{
    stackedWidget->setCurrentIndex(0);
    emit RenameFinished();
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
    if (ConnectionManager->RenameConnection(connectionId, renameTxt->text()).has_value())
        return;
    stackedWidget->setCurrentIndex(0);
    emit RenameFinished();
}

void ConnectionItemWidget::OnGroupItemRenamed(const GroupId &id, const QString &, const QString &newName)
{
    if (id == groupId)
    {
        originalItemName = newName;
        connNameLabel->setText(newName);
        const auto grp = ConnectionManager->GetGroupMetaObject(id);
        this->setToolTip(newName + NEWLINE +                                          //
                         (grp.isSubscription ? (tr("Subscription") + NEWLINE) : "") + //
                         tr("Last Updated: ") + timeToString(grp.lastUpdatedDate));
    }
}
