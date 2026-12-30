#include "qxrayQMLProperty.hpp"
#include "base/qxrayBaseApplication.hpp"
#include "ui/qxrayPlatformApplication.hpp"

#include <QQuickView>

namespace qxray
{
    class qxrayQMLApplication : public qxrayPlatformApplication
    {
        Q_OBJECT
      public:
        explicit qxrayQMLApplication(int &argc, char *argv[]);
        void MessageBoxWarn(QWidget *parent, const QString &title, const QString &text) override;
        void MessageBoxInfo(QWidget *parent, const QString &title, const QString &text) override;
        MessageOpt MessageBoxAsk(QWidget *parent, const QString &title, const QString &text, const QList<MessageOpt> &buttons) override;
        QStringList checkPrerequisitesInternal() override;
        qxrayExitReason runqxrayInternal() override;
        void terminateUIInternal() override;
        void OpenURL(const QString &url) override;

      private slots:
#ifndef qxray_NO_SINGLEAPPLICATON
        void onMessageReceived(quint32, QByteArray) override;
#endif
      private:
        QQuickView qmlViewer;
        qxrayQMLProperty uiProperty;
    };

#ifdef qxrayApplication
#undef qxrayApplication
#endif

#define qxrayApplication qxrayQMLApplication
#define QvQmlApplication static_cast<qxrayQMLApplication *>(qApp)

} // namespace qxray
