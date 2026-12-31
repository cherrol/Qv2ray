#pragma once

#include "base/models/QvConfigIdentifier.hpp"
#include "ui_ConnectionItemWidget.h"

#include <QWidget>

class QLabel;

class ConnectionItemWidget
    : public QWidget
    , private Ui::ConnectionWidget
{
    Q_OBJECT
  public:
    explicit ConnectionItemWidget(const ConnectionGroupPair &id, QWidget *parent = nullptr);
    explicit ConnectionItemWidget(const GroupId &groupId, QWidget *parent = nullptr);
    //
    ~ConnectionItemWidget();
    //
    void BeginRename();
    void CancelRename();
    inline const ConnectionGroupPair Identifier() const
    {
        return { this->connectionId, this->groupId };
    }
    inline bool IsRenaming() const
    {
        return stackedWidget->currentIndex() == 1;
    }
    inline bool IsConnection() const
    {
        return connectionId != NullConnectionId;
    }
    inline bool IsGroup() const
    {
        return !IsConnection() && groupId != NullGroupId;
    }
    bool IsGroupExpanded() const
    {
        return groupExpanded;
    }
    void SetGroupExpanded(bool expanded);
    void RefreshGroupStateIcon();
    void RefreshTheme();
    void RecalculateConnectionsCount();
  signals:
    void RenameFinished();
    void ToggleGroupRequested(const GroupId &groupId);
  protected:
    void mousePressEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void mouseDoubleClickEvent(QMouseEvent *event) override;
  private slots:
    void OnGroupItemRenamed(const GroupId &id, const QString &, const QString &newName);
    void on_doRenameBtn_clicked();

  private:
    explicit ConnectionItemWidget(QWidget *parent = nullptr);
    void RefreshStyle();
    QString originalItemName;
    ConnectionId connectionId;
    GroupId groupId;
    bool groupExpanded = true;
    bool groupStateIconInitialized = false;
    QLabel *groupFolderLabel = nullptr;
};
