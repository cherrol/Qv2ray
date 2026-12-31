#pragma once
#include "base/qxrayBase.hpp"
#include "base/models/ConnectionViewState.hpp"

#include <QPersistentModelIndex>
#include <QSet>
#include <QStandardItem>
#include <QStandardItemModel>
#include <QTreeView>

namespace qxray::ui::widgets::models
{
    enum ConnectionInfoRole
    {
        // 10 -> Magic value.
        ROLE_DISPLAYNAME = Qt::UserRole + 10,
        ROLE_LATENCY,
        ROLE_IMPORTTIME,
        ROLE_LAST_CONNECTED_TIME,
        ROLE_DATA_USAGE,
        ROLE_QUALITY,
        ROLE_AVAILABLE,
        ROLE_IDENTIFIER,
        ROLE_PROTOCOL,
        ROLE_SEARCH
    };

    class ConnectionListHelper : public QObject
    {
        Q_OBJECT
      public:
        ConnectionListHelper(QTreeView *parentView, QObject *parent = nullptr);
        ~ConnectionListHelper();
        void Sort(ConnectionInfoRole, Qt::SortOrder);
        void Filter(const QString &);
        void SetFilterMode(qxray::base::view_state::ConnectionFilterMode mode);
        void ApplyViewState(qxray::base::view_state::ConnectionFilterMode mode, const QStringList &groupIds,
                            ConnectionInfoRole role, Qt::SortOrder order, const QString &filterText);

        // Group expansion state is stored by group id so it survives sorting
        // and filtering, and can be written to the application UI state.
        void SetCollapsedGroups(const QStringList &groupIds);
        QStringList CollapsedGroupIds() const;
        void CollapseAllGroups();
        void ExpandAllGroups();
        bool HasExpandedGroups() const;
        void ToggleGroup(const GroupId &id);
        void RefreshGroupAppearances();
        void RefreshWidgetTheme();
        void BeginRename(const QModelIndex &index);
        bool CancelRename();

        static ConnectionGroupPair Identifier(const QModelIndex &index)
        {
            return index.data(ROLE_IDENTIFIER).value<ConnectionGroupPair>();
        }

        inline QModelIndex GetConnectionPairIndex(const ConnectionGroupPair &id) const
        {
            return model->indexFromItem(pairs[id]);
        }

        inline QModelIndex GetGroupIndex(const GroupId &id) const
        {
            return model->indexFromItem(groups[id]);
        }

      signals:
        void GroupStateChanged();

      private:
        QStandardItem *addConnectionItem(const ConnectionGroupPair &id);
        QStandardItem *addGroupItem(const GroupId &groupId);
        void OnGroupCreated(const GroupId &id, const QString &displayName);
        void OnGroupDeleted(const GroupId &id, const QList<ConnectionId> &connections);
        void OnConnectionCreated(const ConnectionGroupPair &Id, const QString &displayName);
        void OnConnectionDeleted(const ConnectionGroupPair &Id);
        void OnConnectionLinkedWithGroup(const ConnectionGroupPair &id);
        void ApplyFilters();
        void SyncGroupAppearance(const GroupId &id);
        void ScheduleRefresh(const GroupId &id);
        void ScheduleLatencyRepaint(const ConnectionId &id);

      private:
        QTreeView *parentView;
        QStandardItemModel *model;
        QPersistentModelIndex editingIndex;
        //
        QString filterText;
        qxray::base::view_state::ConnectionFilterMode filterMode = qxray::base::view_state::ConnectionFilterMode::All;
        QSet<GroupId> collapsedGroups;
        Qt::SortOrder latencySortOrder = Qt::AscendingOrder;
        Qt::SortOrder qualitySortOrder = Qt::DescendingOrder;
        bool latencySortPending = false;
        QSet<ConnectionId> dirtyLatencyNodes;
        bool rowsFiltered = false;
        bool adjustingExpansion = false;
        bool applyingFilters = false;
        QSet<GroupId> changedGroups;
        //
        QHash<GroupId, QStandardItem *> groups;
        QHash<QStandardItem *, GroupId> groupItems;
        QHash<ConnectionGroupPair, QStandardItem *> pairs;
        QHash<ConnectionId, QList<QStandardItem *>> connections;
    };

} // namespace qxray::ui::widgets::models

using namespace qxray::ui::widgets::models;
