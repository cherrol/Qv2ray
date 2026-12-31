#include "ConnectionModelHelper.hpp"

#include "core/handler/ConfigHandler.hpp"
#include "ui/widgets/common/LatencyDisplay.hpp"
#include "ui/widgets/styles/PineJadeTheme.hpp"
#include "ui/widgets/widgets/ConnectionItemWidget.hpp"
#include "utils/QvHelpers.hpp"

#include <QHelpEvent>
#include <QPainter>
#include <QStyledItemDelegate>
#include <QToolTip>
#include <QTimer>

#define NumericString(i) (QString("%1").arg(i, 30, 10, QLatin1Char('0')))

namespace
{
    // Only group headers and the active rename editor need real widgets.
    // The view requests paint and tooltips for visible connection rows.
    class ConnectionDelegate final : public QStyledItemDelegate
    {
      public:
        explicit ConnectionDelegate(QTreeView *view) : QStyledItemDelegate(view), view(view) {}

        QSize sizeHint(const QStyleOptionViewItem &, const QModelIndex &index) const override
        {
            return { 1, index.parent().isValid() ? 56 : 40 };
        }

        void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override
        {
            if (!index.parent().isValid() || view->indexWidget(index))
                return;

            const auto id = ConnectionListHelper::Identifier(index);
            const bool selected = (option.state & QStyle::State_Selected) || index == view->currentIndex();
            const bool connected = ConnectionManager->IsConnected(id);
            const bool themed = PineJade::isActive();
            const auto &colors = PineJade::palette(PineJade::isDark());
            const auto &palette = option.palette;
            const auto primary = themed ? colors.textPrimary : palette.color(QPalette::Text);
            const auto accent = themed ? colors.accent : palette.color(QPalette::Link);
            const auto highlightText = themed ? colors.selectionFg : palette.color(QPalette::HighlightedText);
            const auto muted = selected ? (themed ? colors.selectionMuted : highlightText) : (themed ? colors.textTertiary : primary);

            painter->save();
            painter->setClipRect(option.rect, Qt::IntersectClip);
            if (selected || (option.state & QStyle::State_MouseOver))
            {
                const auto highlight = themed ? colors.selectionBg : palette.color(QPalette::Highlight);
                const auto hover = themed ? colors.hover : palette.color(QPalette::AlternateBase);
                painter->setRenderHint(QPainter::Antialiasing);
                painter->setBrush(selected ? highlight : hover);
                painter->setPen(Qt::NoPen);
                painter->drawRoundedRect(option.rect, 9, 9);
            }

            auto font = option.font;
            const QRect body = option.rect.adjusted(20, 6, -12, -6);
            const auto draw = [&](QRect line, const QString &text, int pixels, QFont::Weight weight, const QColor &color, bool right) {
                if (line.width() <= 0)
                    return 0;
                font.setPixelSize(pixels);
                font.setWeight(weight);
                painter->setFont(font);
                painter->setPen(color);
                const auto metrics = painter->fontMetrics();
                const int width = qMin(line.width(), metrics.horizontalAdvance(text));
                const auto elided = metrics.elidedText(text, Qt::ElideRight, qMax(0, line.width()));
                painter->drawText(line, Qt::AlignVCenter | (right ? Qt::AlignRight : Qt::AlignLeft) | Qt::TextSingleLine, elided);
                return width;
            };
            const auto report = ConnectionManager->GetLatencyReport(id.connectionId);
            const bool pending = ConnectionManager->IsLatencyTestPending(id.connectionId, GlobalConfig.networkConfig.latencyTestingMethod);
            const auto latency = LatencyDisplay::value(GetConnectionLatency(id.connectionId), report, pending);
            const auto name = (connected ? QStringLiteral("● ") : QString()) + index.data(ROLE_DISPLAYNAME).toString();
            const auto [upload, download] = GetConnectionUsageAmount(id.connectionId);
            const auto traffic = FormatBytes(upload) + QStringLiteral(" / ") + FormatBytes(download);

            QRect top(body.left(), body.top(), body.width(), 24);
            QRect bottom(body.left(), body.top() + 24, body.width(), 18);
            const int latencyWidth = draw(top, latency, 12, selected ? QFont::DemiBold : QFont::Medium,
                                          !selected && themed ? colors.textSecondary : muted, true);
            const int trafficWidth = draw(bottom, traffic, 10, QFont::Normal, muted, true);
            draw(top.adjusted(0, 0, -latencyWidth - 8, 0), name, 14, selected || connected ? QFont::DemiBold : QFont::Medium,
                 selected ? highlightText : connected ? accent : primary, false);
            draw(bottom.adjusted(0, 0, -trafficWidth - 8, 0), index.data(ROLE_PROTOCOL).toString(), 10, QFont::Medium, muted, false);
            painter->restore();
        }

        bool helpEvent(QHelpEvent *event, QAbstractItemView *parent, const QStyleOptionViewItem &option, const QModelIndex &index) override
        {
            if (event->type() != QEvent::ToolTip || !index.parent().isValid())
                return QStyledItemDelegate::helpEvent(event, parent, option, index);
            const auto id = ConnectionListHelper::Identifier(index).connectionId;
            QString tip;
            if (event->pos().x() > option.rect.right() - 115 && event->pos().y() <= option.rect.center().y())
                tip = LatencyDisplay::tooltip(ConnectionManager->GetLatencyReport(id));
            if (tip.isEmpty())
            {
                const auto connection = ConnectionManager->GetConnectionMetaObject(id);
                tip = QStringLiteral("<qt>%1<br>%2%3<br>%4%5</qt>")
                          .arg(connection.displayName.toHtmlEscaped(), ConnectionItemWidget::tr("Last Connected: "), timeToString(connection.lastConnected),
                               ConnectionItemWidget::tr("Last Updated: "), timeToString(connection.lastUpdatedDate));
            }
            QToolTip::showText(event->globalPos(), tip, parent->viewport(), option.rect);
            return true;
        }

      private:
        QTreeView *view;
    };
} // namespace

ConnectionListHelper::ConnectionListHelper(QTreeView *view, QObject *parent) : QObject(parent)
{
    parentView = view;
    model = new QStandardItemModel();
    view->setModel(model);
    view->setItemDelegate(new ConnectionDelegate(view));
    view->setMouseTracking(true);

    connect(parentView, &QTreeView::expanded, this, [this](const QModelIndex &index) {
        const auto *item = model->itemFromIndex(index);
        const auto it = groupItems.constFind(const_cast<QStandardItem *>(item));
        if (it == groupItems.constEnd() || adjustingExpansion)
            return;
        const bool changed = collapsedGroups.remove(it.value());
        SyncGroupAppearance(it.value());
        if (changed)
            emit GroupStateChanged();
    });
    connect(parentView, &QTreeView::collapsed, this, [this](const QModelIndex &index) {
        const auto *item = model->itemFromIndex(index);
        const auto it = groupItems.constFind(const_cast<QStandardItem *>(item));
        if (it == groupItems.constEnd() || adjustingExpansion)
            return;
        const bool changed = !collapsedGroups.contains(it.value());
        collapsedGroups.insert(it.value());
        SyncGroupAppearance(it.value());
        if (changed)
            emit GroupStateChanged();
    });

    for (const auto &group : ConnectionManager->AllGroups())
    {
        addGroupItem(group);
        for (const auto &connection : ConnectionManager->GetConnections(group))
        {
            addConnectionItem({ connection, group });
        }
    }
    const auto renamedLambda = [this](const ConnectionId &id, const QString &, const QString &newName) {
        for (auto *item : connections.value(id))
        {
            item->setData(newName, ROLE_DISPLAYNAME);
            item->setData(newName, Qt::AccessibleTextRole);
            item->setData(newName.toLower() + QLatin1Char('\n') + item->data(ROLE_PROTOCOL).toString().toLower(), ROLE_SEARCH);
            if (!filterText.isEmpty())
                ScheduleRefresh(item->data(ROLE_IDENTIFIER).value<ConnectionGroupPair>().groupId);
        }
    };
    connect(ConnectionManager, &QvConfigHandler::OnConnectionModified, this, [this](const ConnectionId &id) {
        const auto protocol = GetConnectionProtocolString(id);
        for (auto *item : connections.value(id))
        {
            item->setData(protocol.toUpper(), ROLE_PROTOCOL);
            item->setData(protocol, Qt::AccessibleDescriptionRole);
            item->setData(item->data(ROLE_DISPLAYNAME).toString().toLower() + QLatin1Char('\n') + protocol.toLower(), ROLE_SEARCH);
            if (!filterText.isEmpty())
                ScheduleRefresh(item->data(ROLE_IDENTIFIER).value<ConnectionGroupPair>().groupId);
        }
    });
    connect(ConnectionManager, &QvConfigHandler::OnSubscriptionAsyncUpdateFinished, this, &ConnectionListHelper::ScheduleRefresh);

    // A connection may appear in several groups. Route high-frequency
    // updates through its rows instead of broadcasting to every widget.
    connect(ConnectionManager, &QvConfigHandler::OnLatencyTestStarted, this, &ConnectionListHelper::ScheduleLatencyRepaint);
    const auto latencyLambda = [this](const ConnectionId &id, int) {
        ScheduleLatencyRepaint(id);
        const auto report = ConnectionManager->GetLatencyReport(id);
        const int latencyKey = report.sortKey(latencySortOrder == Qt::AscendingOrder);
        const int qualityKey = report.qualitySortKey(qualitySortOrder == Qt::AscendingOrder);
        bool changed = false;
        for (auto *item : connections.value(id))
        {
            const auto updateKey = [&](ConnectionInfoRole role, int key) {
                if (item->data(role).toInt() == key)
                    return;
                item->setData(key, role);
                changed |= model->sortRole() == role;
            };
            updateKey(ROLE_LATENCY, latencyKey);
            updateKey(ROLE_QUALITY, qualityKey);
            const bool available = report.success > 0 && report.median >= 0;
            if (item->data(ROLE_AVAILABLE).toBool() != available)
            {
                item->setData(available, ROLE_AVAILABLE);
                changed |= filterMode == qxray::base::view_state::ConnectionFilterMode::Available;
            }
        }
        if (!changed || latencySortPending)
            return;
        latencySortPending = true;
        QTimer::singleShot(150, this, [this] {
            latencySortPending = false;
            if (model->sortRole() == ROLE_LATENCY)
                Sort(ROLE_LATENCY, latencySortOrder);
            else if (model->sortRole() == ROLE_QUALITY)
                Sort(ROLE_QUALITY, qualitySortOrder);
            else if (filterMode == qxray::base::view_state::ConnectionFilterMode::Available)
                ApplyFilters();
        });
    };

    const auto statsLambda = [this](const ConnectionGroupPair &id) {
        const auto usage = NumericString(GetConnectionTotalData(id.connectionId));
        for (auto *item : connections.value(id.connectionId))
            item->setData(usage, ROLE_DATA_USAGE);
    };

    connect(ConnectionManager, &QvConfigHandler::OnConnectionRemovedFromGroup, this, &ConnectionListHelper::OnConnectionDeleted);
    connect(ConnectionManager, &QvConfigHandler::OnConnectionCreated, this, &ConnectionListHelper::OnConnectionCreated);
    connect(ConnectionManager, &QvConfigHandler::OnConnectionLinkedWithGroup, this, &ConnectionListHelper::OnConnectionLinkedWithGroup);
    connect(ConnectionManager, &QvConfigHandler::OnGroupCreated, this, &ConnectionListHelper::OnGroupCreated);
    connect(ConnectionManager, &QvConfigHandler::OnGroupDeleted, this, &ConnectionListHelper::OnGroupDeleted);
    connect(ConnectionManager, &QvConfigHandler::OnConnectionRenamed, this, renamedLambda);
    connect(ConnectionManager, &QvConfigHandler::OnLatencyTestFinished, this, latencyLambda);
    connect(ConnectionManager, &QvConfigHandler::OnStatsAvailable, this, statsLambda);
    connect(ConnectionManager, &QvConfigHandler::OnConnected, this, [this](const ConnectionGroupPair &id) {
        ApplyFilters();
        const auto index = GetConnectionPairIndex(id);
        if (!index.isValid())
            return;
        parentView->selectionModel()->select(index, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
        parentView->setCurrentIndex(index);
        parentView->scrollTo(index);
        parentView->clicked(index);
    });
    connect(ConnectionManager, &QvConfigHandler::OnDisconnected, this, [this](const ConnectionGroupPair &) {
        ApplyFilters();
        parentView->viewport()->update();
    });
    connect(ConnectionManager, &QvConfigHandler::OnGroupRenamed, this, [this](const GroupId &id, const QString &, const QString &name) {
        if (auto *group = groups.value(id))
            group->setData(name.toLower(), ROLE_SEARCH);
        if (!filterText.isEmpty())
            ApplyFilters();
    });
    ApplyFilters();
}

ConnectionListHelper::~ConnectionListHelper()
{
    delete model;
}

void ConnectionListHelper::Sort(ConnectionInfoRole role, Qt::SortOrder order)
{
    const bool reportSort = role == ROLE_LATENCY || role == ROLE_QUALITY;
    auto &previousOrder = role == ROLE_QUALITY ? qualitySortOrder : latencySortOrder;
    if (reportSort && order != previousOrder)
    {
        previousOrder = order;
        for (auto it = connections.cbegin(); it != connections.cend(); ++it)
        {
            const auto report = ConnectionManager->GetLatencyReport(it.key());
            const int key = role == ROLE_QUALITY ? report.qualitySortKey(order == Qt::AscendingOrder) : report.sortKey(order == Qt::AscendingOrder);
            for (auto *item : it.value())
                item->setData(key, role);
        }
    }
    adjustingExpansion = true;
    model->setSortRole(role);
    model->sort(0, reportSort ? Qt::AscendingOrder : order);
    adjustingExpansion = false;
    ApplyFilters();
}

void ConnectionListHelper::Filter(const QString &key)
{
    if (filterText == key)
        return;
    filterText = key;
    ApplyFilters();
}

void ConnectionListHelper::SetFilterMode(qxray::base::view_state::ConnectionFilterMode mode)
{
    if (filterMode == mode)
        return;
    filterMode = mode;
    ApplyFilters();
}

void ConnectionListHelper::ApplyViewState(qxray::base::view_state::ConnectionFilterMode mode, const QStringList &groupIds,
                                          ConnectionInfoRole role, Qt::SortOrder order, const QString &text)
{
    if (!parentView || !model)
        return;
    filterMode = mode;
    filterText = text;
    collapsedGroups.clear();
    for (const auto &groupId : groupIds)
    {
        const GroupId id(groupId);
        if (groups.contains(id))
            collapsedGroups.insert(id);
    }
    Sort(role, order);
    emit GroupStateChanged();
}

void ConnectionListHelper::ApplyFilters()
{
    using namespace qxray::base::view_state;
    if (!parentView || !model || applyingFilters)
        return;
    applyingFilters = true;
    const bool previousExpansion = adjustingExpansion;
    adjustingExpansion = true;
    const auto search = filterText.trimmed().toLower();
    const bool filtering = !search.isEmpty() || filterMode != ConnectionFilterMode::All;
    const bool checkConnected = filterMode == ConnectionFilterMode::Connected || filterMode == ConnectionFilterMode::Disconnected;

    // Walk actual rows, including after a sort. Looking up every item by ID
    // and then asking the item for its row can repeatedly scan its siblings.
    for (int g = 0; g < model->rowCount(); ++g)
    {
        const auto groupIndex = model->index(g, 0);
        const auto groupId = Identifier(groupIndex).groupId;
        const auto *group = model->item(g);
        const bool matchesGroup = search.isEmpty() || group->data(ROLE_SEARCH).toString().contains(search);
        const int count = group->rowCount();
        bool visibleGroup = !filtering || (count == 0 && matchesGroup && MatchesConnectionFilter(filterMode, false, false));
        if (filtering || rowsFiltered)
        {
            for (int row = 0; row < count; ++row)
            {
                const auto *item = group->child(row);
                const bool matchesText = matchesGroup || item->data(ROLE_SEARCH).toString().contains(search);
                const bool connected = checkConnected && ConnectionManager->IsConnected(item->data(ROLE_IDENTIFIER).value<ConnectionGroupPair>());
                const bool available = filterMode == ConnectionFilterMode::Available && item->data(ROLE_AVAILABLE).toBool();
                const bool visible = matchesText && MatchesConnectionFilter(filterMode, connected, available);
                if (parentView->isRowHidden(row, groupIndex) == visible)
                    parentView->setRowHidden(row, groupIndex, !visible);
                visibleGroup |= visible;
            }
        }
        if (parentView->isRowHidden(g, {}) == visibleGroup)
            parentView->setRowHidden(g, {}, !visibleGroup);
        const bool shouldExpand = visibleGroup && !collapsedGroups.contains(groupId);
        if (parentView->isExpanded(groupIndex) != shouldExpand)
            parentView->setExpanded(groupIndex, shouldExpand);
        SyncGroupAppearance(groupId);
    }
    rowsFiltered = filtering;
    adjustingExpansion = previousExpansion;
    applyingFilters = false;
}

void ConnectionListHelper::ScheduleLatencyRepaint(const ConnectionId &id)
{
    // Pending indicators may change even if sort keys do not. Resolve
    // visible rows once per turn, including linked copies of the same ID.
    const bool scheduled = !dirtyLatencyNodes.isEmpty();
    dirtyLatencyNodes.insert(id);
    if (scheduled)
        return;
    QTimer::singleShot(0, this, [this] {
        QSet<ConnectionId> dirty;
        dirty.swap(dirtyLatencyNodes);
        auto *viewport = parentView->viewport();
        if (!viewport->isVisible())
            return;
        auto index = parentView->indexAt(QPoint(viewport->width() / 2, 0));
        while (index.isValid())
        {
            const auto rect = parentView->visualRect(index);
            if (rect.top() >= viewport->height())
                break;
            if (dirty.contains(Identifier(index).connectionId))
                viewport->update(rect);
            index = parentView->indexBelow(index);
        }
    });
}

void ConnectionListHelper::BeginRename(const QModelIndex &index)
{
    const auto id = Identifier(index);
    if (id.isEmpty())
        return;
    CancelRename();
    parentView->scrollTo(index);
    auto *editor = new ConnectionItemWidget(id, parentView);
    editingIndex = index;
    connect(editor, &ConnectionItemWidget::RenameFinished, this, [this, editor] {
        if (editingIndex.isValid() && parentView->indexWidget(editingIndex) == editor)
            CancelRename();
    });
    parentView->setIndexWidget(index, editor);
    editor->BeginRename();
}

bool ConnectionListHelper::CancelRename()
{
    if (!editingIndex.isValid())
        return false;
    const QModelIndex index = editingIndex;
    editingIndex = QPersistentModelIndex{};
    parentView->setIndexWidget(index, nullptr);
    parentView->setFocus();
    return true;
}

void ConnectionListHelper::ScheduleRefresh(const GroupId &id)
{
    // Imports and subscription updates can change thousands of rows in one turn.
    const bool scheduled = !changedGroups.isEmpty();
    changedGroups.insert(id);
    if (scheduled)
        return;
    QTimer::singleShot(0, this, [this] {
        QSet<GroupId> changed;
        changed.swap(changedGroups);
        for (const auto &id : changed)
        {
            if (auto *item = groups.value(id))
                if (auto *widget = qobject_cast<ConnectionItemWidget *>(parentView->indexWidget(item->index())))
                    widget->RecalculateConnectionsCount();
        }
        ApplyFilters();
    });
}

void ConnectionListHelper::RefreshWidgetTheme()
{
    parentView->viewport()->update();
    if (auto *editor = qobject_cast<ConnectionItemWidget *>(parentView->indexWidget(editingIndex)))
        editor->RefreshTheme();
    for (auto it = groups.constBegin(); it != groups.constEnd(); ++it)
    {
        const auto index = model->indexFromItem(it.value());
        if (auto *widget = qobject_cast<ConnectionItemWidget *>(parentView->indexWidget(index)))
            widget->RefreshTheme();
    }
}

void ConnectionListHelper::SyncGroupAppearance(const GroupId &groupId)
{
    auto *item = groups.value(groupId, nullptr);
    if (!item)
        return;
    const auto index = model->indexFromItem(item);
    if (auto *widget = qobject_cast<ConnectionItemWidget *>(parentView->indexWidget(index)))
        widget->SetGroupExpanded(parentView->isExpanded(index));
}

void ConnectionListHelper::RefreshGroupAppearances()
{
    for (const auto &groupId : groups.keys())
        SyncGroupAppearance(groupId);
}

void ConnectionListHelper::SetCollapsedGroups(const QStringList &groupIds)
{
    collapsedGroups.clear();
    for (const auto &groupId : groupIds)
    {
        const GroupId id(groupId);
        if (groups.contains(id))
            collapsedGroups.insert(id);
    }
    ApplyFilters();
    emit GroupStateChanged();
}

QStringList ConnectionListHelper::CollapsedGroupIds() const
{
    QStringList result;
    for (const auto &groupId : ConnectionManager->AllGroups())
    {
        if (groups.contains(groupId) && collapsedGroups.contains(groupId))
            result.append(groupId.toString());
    }
    return result;
}

void ConnectionListHelper::CollapseAllGroups()
{
    for (const auto &groupId : groups.keys())
        collapsedGroups.insert(groupId);
    ApplyFilters();
    emit GroupStateChanged();
}

void ConnectionListHelper::ExpandAllGroups()
{
    collapsedGroups.clear();
    ApplyFilters();
    emit GroupStateChanged();
}

bool ConnectionListHelper::HasExpandedGroups() const
{
    for (const auto &groupId : groups.keys())
    {
        if (!collapsedGroups.contains(groupId))
            return true;
    }
    return false;
}

void ConnectionListHelper::ToggleGroup(const GroupId &id)
{
    if (!groups.contains(id))
        return;
    const auto index = model->indexFromItem(groups.value(id));
    const bool expanded = !parentView->isExpanded(index);
    adjustingExpansion = true;
    parentView->setExpanded(index, expanded);
    adjustingExpansion = false;
    if (expanded)
        collapsedGroups.remove(id);
    else
        collapsedGroups.insert(id);
    SyncGroupAppearance(id);
    emit GroupStateChanged();
}

QStandardItem *ConnectionListHelper::addConnectionItem(const ConnectionGroupPair &id)
{
    // Create Standard Item
    auto connectionItem = new QStandardItem();
    const auto name = GetDisplayName(id.connectionId);
    const auto protocol = GetConnectionProtocolString(id.connectionId);
    connectionItem->setData(QVariant::fromValue(id), ROLE_IDENTIFIER);
    connectionItem->setData(name, ROLE_DISPLAYNAME);
    connectionItem->setData(name, Qt::AccessibleTextRole);
    connectionItem->setData(protocol.toUpper(), ROLE_PROTOCOL);
    connectionItem->setData(protocol, Qt::AccessibleDescriptionRole);
    connectionItem->setData(name.toLower() + QLatin1Char('\n') + protocol.toLower(), ROLE_SEARCH);
    const auto report = ConnectionManager->GetLatencyReport(id.connectionId);
    connectionItem->setData(report.sortKey(latencySortOrder == Qt::AscendingOrder), ROLE_LATENCY);
    connectionItem->setData(report.qualitySortKey(qualitySortOrder == Qt::AscendingOrder), ROLE_QUALITY);
    connectionItem->setData(report.success > 0 && report.median >= 0, ROLE_AVAILABLE);
    connectionItem->setData(NumericString(GetConnectionTotalData(id.connectionId)), ConnectionInfoRole::ROLE_DATA_USAGE);
    //
    // Find groups
    const auto groupIndex = groups.contains(id.groupId) ? groups[id.groupId] : addGroupItem(id.groupId);
    // Append into model
    groupIndex->appendRow(connectionItem);
    pairs[id] = connectionItem;
    connections[id.connectionId].append(connectionItem);
    return connectionItem;
}

QStandardItem *ConnectionListHelper::addGroupItem(const GroupId &groupId)
{
    // Create Item
    const auto item = new QStandardItem();
    item->setData(QVariant::fromValue(ConnectionGroupPair{ NullConnectionId, groupId }), ROLE_IDENTIFIER);
    item->setData(GetDisplayName(groupId).toLower(), ROLE_SEARCH);
    // Set item into model
    model->appendRow(item);
    // Get item index
    const auto index = item->index();
    auto *widget = new ConnectionItemWidget(groupId, parentView);
    connect(widget, &ConnectionItemWidget::ToggleGroupRequested, this, &ConnectionListHelper::ToggleGroup);
    parentView->setIndexWidget(index, widget);
    groups[groupId] = item;
    groupItems[item] = groupId;
    widget->SetGroupExpanded(!collapsedGroups.contains(groupId));
    return item;
}

void ConnectionListHelper::OnConnectionCreated(const ConnectionGroupPair &id, const QString &)
{
    addConnectionItem(id);
    ScheduleRefresh(id.groupId);
}

void ConnectionListHelper::OnConnectionDeleted(const ConnectionGroupPair &id)
{
    auto item = pairs.take(id);
    if (!item)
        return;
    const auto index = model->indexFromItem(item);
    if (!index.isValid())
        return;
    auto it = connections.find(id.connectionId);
    if (it != connections.end() && it->removeAll(item) && it->isEmpty())
        connections.erase(it);
    model->removeRow(index.row(), index.parent());
    ScheduleRefresh(id.groupId);
}

void ConnectionListHelper::OnConnectionLinkedWithGroup(const ConnectionGroupPair &pairId)
{
    addConnectionItem(pairId);
    ScheduleRefresh(pairId.groupId);
}

void ConnectionListHelper::OnGroupCreated(const GroupId &id, const QString &)
{
    addGroupItem(id);
    ApplyFilters();
    emit GroupStateChanged();
}

void ConnectionListHelper::OnGroupDeleted(const GroupId &id, const QList<ConnectionId> &connections)
{
    for (const auto &conn : connections)
    {
        const ConnectionGroupPair pair{ conn, id };
        OnConnectionDeleted(pair);
    }
    const auto item = groups.take(id);
    if (!item)
        return;
    collapsedGroups.remove(id);
    groupItems.remove(item);
    const auto index = model->indexFromItem(item);
    if (!index.isValid())
        return;
    model->removeRow(index.row(), index.parent());
    ApplyFilters();
    emit GroupStateChanged();
}
