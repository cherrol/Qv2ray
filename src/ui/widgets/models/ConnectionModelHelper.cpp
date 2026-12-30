#include "ConnectionModelHelper.hpp"

#include "core/handler/ConfigHandler.hpp"
#include "ui/widgets/widgets/ConnectionItemWidget.hpp"

#define NumericString(i) (QString("%1").arg(i, 30, 10, QLatin1Char('0')))

ConnectionListHelper::ConnectionListHelper(QTreeView *view, QObject *parent) : QObject(parent)
{
    parentView = view;
    model = new QStandardItemModel();
    view->setModel(model);
    connect(parentView->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this]() { SyncSelection(); });
    connect(parentView->selectionModel(), &QItemSelectionModel::currentChanged, this, [this]() { SyncSelection(); });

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
        for (const auto &gid : ConnectionManager->GetConnectionContainedIn(id))
        {
            ConnectionGroupPair pair{ id, gid };
            if (pairs.contains(pair))
                pairs[pair]->setData(newName, ROLE_DISPLAYNAME);
        }
        ApplyFilters();
    };

    const auto latencyLambda = [this](const ConnectionId &id, const int avg) {
        for (const auto &gid : ConnectionManager->GetConnectionContainedIn(id))
        {
            ConnectionGroupPair pair{ id, gid };
            if (pairs.contains(pair))
                pairs[pair]->setData(NumericString(avg), ROLE_LATENCY);
        }
    };

    const auto statsLambda = [this](const ConnectionGroupPair &id, const QMap<StatisticsType, QvStatsSpeedData> &data) {
        Q_UNUSED(data)
        if (connections.contains(id.connectionId))
        {
            for (const auto &index : connections[id.connectionId])
                index->setData(NumericString(GetConnectionTotalData(id.connectionId)), ROLE_DATA_USAGE);
        }
    };

    connect(ConnectionManager, &QvConfigHandler::OnConnectionRemovedFromGroup, this, &ConnectionListHelper::OnConnectionDeleted);
    connect(ConnectionManager, &QvConfigHandler::OnConnectionCreated, this, &ConnectionListHelper::OnConnectionCreated);
    connect(ConnectionManager, &QvConfigHandler::OnConnectionLinkedWithGroup, this, &ConnectionListHelper::OnConnectionLinkedWithGroup);
    connect(ConnectionManager, &QvConfigHandler::OnGroupCreated, this, &ConnectionListHelper::OnGroupCreated);
    connect(ConnectionManager, &QvConfigHandler::OnGroupDeleted, this, &ConnectionListHelper::OnGroupDeleted);
    connect(ConnectionManager, &QvConfigHandler::OnConnectionRenamed, this, renamedLambda);
    connect(ConnectionManager, &QvConfigHandler::OnLatencyTestFinished, this, latencyLambda);
    connect(ConnectionManager, &QvConfigHandler::OnStatsAvailable, this, statsLambda);
    connect(ConnectionManager, &QvConfigHandler::OnConnected, this, [this](const ConnectionGroupPair &) { ApplyFilters(); });
    connect(ConnectionManager, &QvConfigHandler::OnDisconnected, this, [this](const ConnectionGroupPair &) { ApplyFilters(); });
    connect(ConnectionManager, &QvConfigHandler::OnGroupRenamed, this, [this](const GroupId &, const QString &, const QString &) { ApplyFilters(); });
    ApplyFilters();
}

ConnectionListHelper::~ConnectionListHelper()
{
    delete model;
}

void ConnectionListHelper::Sort(ConnectionInfoRole role, Qt::SortOrder order)
{
    adjustingExpansion = true;
    model->setSortRole(role);
    model->sort(0, order);
    adjustingExpansion = false;
    ApplyFilters();
}

void ConnectionListHelper::Filter(const QString &key)
{
    filterText = key;
    ApplyFilters();
}

void ConnectionListHelper::SetFilterMode(qxray::base::view_state::ConnectionFilterMode mode)
{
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
    adjustingExpansion = true;
    model->setSortRole(role);
    model->sort(0, order);
    adjustingExpansion = false;
    ApplyFilters();
    emit GroupStateChanged();
}

void ConnectionListHelper::ApplyFilters()
{
    if (!parentView || !model || applyingFilters)
        return;
    applyingFilters = true;
    const bool previousExpansion = adjustingExpansion;
    adjustingExpansion = true;
    const bool updatesWereEnabled = parentView->updatesEnabled();
    parentView->setUpdatesEnabled(false);
    const QString searchString = filterText.toLower();
    for (const auto &groupId : ConnectionManager->AllGroups())
    {
        if (!groups.contains(groupId))
            continue;
        const auto groupItem = groups[groupId];
        const auto groupIndex = model->indexFromItem(groupItem);
        auto *groupWidget = qobject_cast<ConnectionItemWidget *>(parentView->indexWidget(groupIndex));
        bool isTotallyHide = true;
        const auto connectionIds = ConnectionManager->GetConnections(groupId);
        for (const auto &connectionId : connectionIds)
        {
            const ConnectionGroupPair pair{ connectionId, groupId };
            if (!pairs.contains(pair))
                continue;
            const auto connectionItem = model->indexFromItem(pairs[pair]);
            auto *connectionWidget = qobject_cast<ConnectionItemWidget *>(parentView->indexWidget(connectionItem));
            const bool searchMatched = connectionWidget ? connectionWidget->NameMatchedLower(searchString) : true;
            const bool stateMatched = qxray::base::view_state::MatchesConnectionFilter(filterMode, ConnectionManager->IsConnected(pair));
            const bool visible = searchMatched && stateMatched;
            if (parentView->isRowHidden(connectionItem.row(), connectionItem.parent()) != !visible)
                parentView->setRowHidden(connectionItem.row(), connectionItem.parent(), !visible);
            isTotallyHide &= !visible;
        }
        if (connectionIds.isEmpty())
        {
            // Keep empty groups discoverable unless a state filter or search
            // specifically excludes them.
            const bool searchMatched = groupWidget ? groupWidget->NameMatchedLower(searchString) : searchString.isEmpty();
            isTotallyHide = !(searchMatched && filterMode != qxray::base::view_state::ConnectionFilterMode::Connected);
        }
        if (groupWidget)
        {
            if (groupWidget->isHidden() != isTotallyHide)
                groupWidget->setHidden(isTotallyHide);
        }
        const bool shouldExpand = !isTotallyHide && !collapsedGroups.contains(groupId);
        if (parentView->isExpanded(groupIndex) != shouldExpand)
            parentView->setExpanded(groupIndex, shouldExpand);
    }
    adjustingExpansion = previousExpansion;
    for (const auto &groupId : groups.keys())
        SyncGroupAppearance(groupId);
    SyncSelection();
    applyingFilters = false;
    parentView->setUpdatesEnabled(updatesWereEnabled);
}

void ConnectionListHelper::SyncSelection()
{
    if (!parentView || !model || !parentView->selectionModel())
        return;
    const auto current = parentView->currentIndex();
    for (auto it = pairs.constBegin(); it != pairs.constEnd(); ++it)
    {
        const auto index = model->indexFromItem(it.value());
        if (auto *widget = qobject_cast<ConnectionItemWidget *>(parentView->indexWidget(index)))
            widget->SetSelected(parentView->selectionModel()->isSelected(index) || index == current);
    }
}

void ConnectionListHelper::RefreshWidgetTheme()
{
    for (auto it = pairs.constBegin(); it != pairs.constEnd(); ++it)
    {
        const auto index = model->indexFromItem(it.value());
        if (auto *widget = qobject_cast<ConnectionItemWidget *>(parentView->indexWidget(index)))
            widget->RefreshTheme();
    }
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
    connectionItem->setData(GetDisplayName(id.connectionId), ConnectionInfoRole::ROLE_DISPLAYNAME);
    connectionItem->setData(NumericString(GetConnectionLatency(id.connectionId)), ConnectionInfoRole::ROLE_LATENCY);
    connectionItem->setData(NumericString(GetConnectionTotalData(id.connectionId)), ConnectionInfoRole::ROLE_DATA_USAGE);
    //
    // Find groups
    const auto groupIndex = groups.contains(id.groupId) ? groups[id.groupId] : addGroupItem(id.groupId);
    // Append into model
    groupIndex->appendRow(connectionItem);
    const auto connectionIndex = connectionItem->index();
    //
    auto widget = new ConnectionItemWidget(id, parentView);
    connect(widget, &ConnectionItemWidget::RequestWidgetFocus, [widget, connectionIndex, this]() {
        if (parentView->selectionModel())
            parentView->selectionModel()->select(connectionIndex, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
        parentView->setCurrentIndex(connectionIndex);
        parentView->scrollTo(connectionIndex);
        parentView->clicked(connectionIndex);
    });
    //
    parentView->setIndexWidget(connectionIndex, widget);
    pairs[id] = connectionItem;
    connections[id.connectionId].append(connectionItem);
    return connectionItem;
}

QStandardItem *ConnectionListHelper::addGroupItem(const GroupId &groupId)
{
    // Create Item
    const auto item = new QStandardItem();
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
    ApplyFilters();
}

void ConnectionListHelper::OnConnectionDeleted(const ConnectionGroupPair &id)
{
    auto item = pairs.take(id);
    if (!item)
        return;
    const auto index = model->indexFromItem(item);
    if (!index.isValid())
        return;
    model->removeRow(index.row(), index.parent());
    connections[id.connectionId].removeAll(item);
    ApplyFilters();
}

void ConnectionListHelper::OnConnectionLinkedWithGroup(const ConnectionGroupPair &pairId)
{
    addConnectionItem(pairId);
    ApplyFilters();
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
