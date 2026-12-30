#include "base/qxrayBaseApplication.hpp"
#include "src/ui/qxrayPlatformApplication.hpp"

namespace qxray
{
    class qxrayCliApplication : public qxrayPlatformApplication
    {
        Q_OBJECT
      public:
        explicit qxrayCliApplication(int &argc, char *argv[]);
        QStringList checkPrerequisitesInternal() override;
        qxrayExitReason runqxrayInternal() override;

      public:
        void MessageBoxWarn(QWidget *, const QString &, const QString &) override
        {
        }
        void MessageBoxInfo(QWidget *, const QString &, const QString &) override
        {
        }
        MessageOpt MessageBoxAsk(QWidget *, const QString &, const QString &, const QList<MessageOpt> &) override
        {
            return OK;
        }
        void OpenURL(const QString &) override
        {
        }

      private:
        void terminateUIInternal() override;
#ifndef qxray_NO_SINGLEAPPLICATON
        void onMessageReceived(quint32 clientID, QByteArray msg) override;
#endif
    };

#ifdef qxrayApplication
#undef qxrayApplication
#endif

#define qxrayApplication qxrayCliApplication
#define QvCliApplication static_cast<qxrayCliApplication *>(qApp)

} // namespace qxray
