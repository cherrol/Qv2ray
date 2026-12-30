#pragma once
#include "QvAutoCompleteTextEdit.hpp"
#include "base/qxrayBase.hpp"
#include "ui_RouteSettingsMatrix.h"

#include <QMenu>
#include <QWidget>
#include <optional>

class RouteSettingsMatrixWidget
    : public QWidget
    , private Ui::RouteSettingsMatrix
{
    Q_OBJECT

  public:
    RouteSettingsMatrixWidget(const QString &assetsDirPath, QWidget *parent = nullptr);
    void SetRouteConfig(const QvConfig_Route &conf);
    QvConfig_Route GetRouteConfig() const;
    bool IsDirty() const
    {
        return dirty;
    }
    ~RouteSettingsMatrixWidget();

  signals:
    // Emitted after any user edit (text, combo box, imported/built-in scheme).
    // Parent windows that own the routing id can connect this to persist the
    // result immediately instead of waiting for the dialog to be accepted.
    void routeConfigChanged();

  private:
    std::optional<QString> openFileDialog();
    std::optional<QString> saveFileDialog();
    QList<QAction *> getBuiltInSchemes();
    QAction *schemeToAction(const QString &name, const QvConfig_Route &scheme);
    void MarkDirty();

  private:
    QMenu *builtInSchemesMenu;

  private slots:
    void on_importSchemeBtn_clicked();
    void on_exportSchemeBtn_clicked();

  private:
    const QString &assetsDirPath;
    bool dirty = false;
    bool updating = false;

  private:
    qxray::ui::widgets::AutoCompleteTextEdit *directDomainTxt;
    qxray::ui::widgets::AutoCompleteTextEdit *proxyDomainTxt;
    qxray::ui::widgets::AutoCompleteTextEdit *blockDomainTxt;
    //
    qxray::ui::widgets::AutoCompleteTextEdit *directIPTxt;
    qxray::ui::widgets::AutoCompleteTextEdit *blockIPTxt;
    qxray::ui::widgets::AutoCompleteTextEdit *proxyIPTxt;
};
