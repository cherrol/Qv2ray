#include "core/handler/ConfigHandler.hpp"
#include "core/handler/RouteHandler.hpp"
#include "ui/widgets/models/ConnectionModelHelper.hpp"

#include <QApplication>
#include <QElapsedTimer>
#include <QLineEdit>
#include <QScopedValueRollback>
#include <QTemporaryDir>
#include <cstdio>

// Exercise the real view without registering the desktop client, a system
// tray, or any system proxy. All data is synthetic and local to this test.
class ListApplication final : public QApplication, public qxrayApplicationInterface
{
  public:
    ListApplication(int &argc, char **argv) : QApplication(argc, argv) {}
    void MessageBoxWarn(QWidget *, const QString &, const QString &message) override { qFatal("%s", qPrintable(message)); }
    void MessageBoxInfo(QWidget *, const QString &, const QString &) override {}
    MessageOpt MessageBoxAsk(QWidget *, const QString &, const QString &, const QList<MessageOpt> &) override { return No; }
    void OpenURL(const QString &) override {}
};

int main(int argc, char **argv)
{
    ListApplication app(argc, argv);
    QTemporaryDir folder;
    if (!folder.isValid())
        return 1;
    app.ConfigPath = folder.path() + "/";
    app.StartupArguments.noPlugins = app.StartupArguments.noAPI = true;
    const int count = qBound(100, qEnvironmentVariableIntValue("QXRAY_TEST_ROWS"), 10000);
    QJsonObject nodes;
    GroupObject group;
    group.displayName = "Primary";
    for (int i = 0; i < count; ++i)
    {
        ConnectionObject node;
        node.displayName = QStringLiteral("alpha-%1").arg(i, 5, 10, QLatin1Char('0'));
        node.protocolLabel = i % 2 ? "vmess+ws" : "socks";
        nodes.insert(node.displayName, node.toJson());
        group.connections.append(ConnectionId(node.displayName));
    }
    const GroupId other("linked");
    GroupObject linked;
    linked.displayName = "Secondary";
    linked.connections = { group.connections.first() };
    QvPluginHost plugins;
    QScopedValueRollback pluginGuard(PluginHost, &plugins);
    RouteHandler routes(QJsonObject{});
    QScopedValueRollback routeGuard(RouteManager, &routes);
    QScopedValueRollback kernelGuard(KernelInstance);
    QScopedValueRollback connectionGuard(ConnectionManager);
    QvConfigHandler manager(nodes, { { DefaultGroupId.toString(), group.toJson() }, { other.toString(), linked.toJson() } });
    ConnectionManager = &manager;
    QTreeView view;
    view.resize(480, 600);
    QElapsedTimer timer;
    timer.start();
    ConnectionListHelper helper(&view);
    view.show();
    app.processEvents();
    const auto startup = timer.elapsed();
    const ConnectionGroupPair first{ group.connections.first(), DefaultGroupId };
    const ConnectionGroupPair second{ group.connections.at(1), DefaultGroupId };
    const ConnectionGroupPair copy{ first.connectionId, other };
    auto hidden = [&](const ConnectionGroupPair &id) {
        const auto index = helper.GetConnectionPairIndex(id);
        return !index.isValid() || view.isRowHidden(index.row(), index.parent());
    };
    if (view.model()->rowCount(helper.GetGroupIndex(DefaultGroupId)) != count || hidden(first) || hidden(copy))
        return 2;
    timer.restart();
    helper.Filter("VMESS");
    app.processEvents();
    const auto search = timer.elapsed();
    if (!hidden(first) || !hidden(copy) || hidden(second))
        return 3;
    helper.Filter("secondary");
    if (!hidden(first) || hidden(copy))
        return 4;
    helper.Filter({});
    helper.CollapseAllGroups();
    if (helper.HasExpandedGroups())
        return 5;
    helper.ExpandAllGroups();
    helper.Sort(ROLE_DISPLAYNAME, Qt::DescendingOrder);
    const auto index = helper.GetConnectionPairIndex(first);
    if (!index.isValid() || index.row() != count - 1 || !helper.HasExpandedGroups() || helper.Identifier(index) != first)
        return 6;
    view.scrollTo(index);
    view.setCurrentIndex(index);
    app.processEvents();
    if (view.currentIndex() != index || !view.visualRect(index).intersects(view.viewport()->rect()))
        return 7;
    if (view.indexWidget(index))
        return 10;
    helper.BeginRename(index);
    if (!view.indexWidget(index) || !view.indexWidget(index)->findChild<QLineEdit *>("renameTxt"))
        return 11;
    if (!helper.CancelRename() || view.indexWidget(index))
        return 12;
    if (!manager.RemoveConnectionFromGroup(copy.connectionId, copy.groupId))
        return 8;
    app.processEvents();
    if (!manager.IsValidId(first.connectionId) || hidden(first) || view.model()->rowCount(helper.GetGroupIndex(other)) != 0)
        return 9;
    std::printf("rows=%d first_paint_ms=%lld protocol_search_ms=%lld\n", count, static_cast<long long>(startup),
                static_cast<long long>(search));
    return 0;
}
