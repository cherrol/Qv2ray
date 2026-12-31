#pragma once

#include "core/handler/ConfigHandler.hpp"
#include "ui/common/QvMessageBus.hpp"
#include "ui_ConnectionInfoWidget.h"

#include <QWidget>

class QLabel;
class QPushButton;
class QTimer;

class ConnectionInfoWidget
    : public QWidget
    , private Ui::ConnectionInfoWidget
{
    Q_OBJECT

  public:
    explicit ConnectionInfoWidget(QWidget *parent = nullptr);
    void ShowDetails(const ConnectionGroupPair &_identifier);
    ~ConnectionInfoWidget();

  signals:
    void OnEditRequested(const ConnectionId &id);
    void OnJsonEditRequested(const ConnectionId &id);

  protected:
    bool eventFilter(QObject *object, QEvent *event) override;

  private slots:
    void on_connectBtn_clicked();
    void on_editBtn_clicked();
    void on_editJsonBtn_clicked();
    void on_deleteBtn_clicked();

    void OnGroupRenamed(const GroupId &id, const QString &oldName, const QString &newName);
    void OnConnected(const ConnectionGroupPair &id);
    void OnDisConnected(const ConnectionGroupPair &id);
    void OnConnectionModified(const ConnectionId &id);
    void OnConnectionModified_Pair(const ConnectionGroupPair &id);
    void on_latencyBtn_clicked();

  private:
    void updateColorScheme();
    void UpdateHeroState();
    void UpdateLatencyDisplay(int latency);
    void UpdateLatencyDetails();
    void UpdateBandwidthDisplay();
    void UpdateLocalProxy();
    void RefreshQrBlur();
    void ScheduleGroupDetailsRefresh();
    void RefreshSelectedGroupDetails();
    QvMessageBusSlotDecl;
    ConnectionId connectionId = NullConnectionId;
    GroupId groupId = NullGroupId;
    //
    bool isRealPixmapShown = false;
    QPixmap qrPixmap;
    QPixmap qrPixmapBlured;
    bool hasConnectionDetailCache = false;
    ConnectionId cachedDetailConnectionId = NullConnectionId;
    GroupId cachedDetailGroupId = NullGroupId;
    quint64 cachedDetailContentHash = 0;
    QString cachedShareLink;
    bool hasQrCache = false;
    QString cachedQrShareLink;
    int cachedQrSize = 0;
    QString cachedQrBlurKey;
    bool hasGroupShareCache = false;
    GroupId cachedGroupShareId = NullGroupId;
    quint64 cachedGroupShareHash = 0;
    QString cachedGroupShareText;
    QTimer *groupDetailsRefreshTimer = nullptr;
    QLabel *heroIcon = nullptr;
    QLabel *heroProtocolLabel = nullptr;
    QLabel *statusPill = nullptr;
    QLabel *endpointValueLabel = nullptr;
    QLabel *localProxyValueLabel = nullptr;
    QLabel *latencyCaption = nullptr;
    QLabel *activeLatencyLabel = nullptr;
    QLabel *latencyValueLabel = nullptr;
    QLabel *latencyDetailsLabel = nullptr;
    QLabel *latencyTrendLabel = nullptr;
    QLabel *bandwidthSummaryLabel = nullptr;
    QPushButton *bandwidthDownloadBtn = nullptr;
    QPushButton *bandwidthUploadBtn = nullptr;
    QString bandwidthInProgressDirection;
    int bandwidthInProgressPercent = 0;
    double bandwidthInProgressMbps = 0.0;
    QFrame *heroDivider = nullptr;
    QFrame *detailsPanel = nullptr;
    QToolButton *detailsToggleBtn = nullptr;
};
