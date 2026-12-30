#include "base/qxrayBaseApplication.hpp"
using namespace qxray;
int fakeArgc = 0;
char *fakeArgv[]{ nullptr };

class QvTestApplication
    : public QCoreApplication
    , public qxrayApplicationInterface
{
  public:
    explicit QvTestApplication() : QCoreApplication(fakeArgc, fakeArgv), qxrayApplicationInterface(){};
    virtual void MessageBoxWarn(QWidget *, const QString &, const QString &) override{};
    virtual void MessageBoxInfo(QWidget *, const QString &, const QString &) override{};
    virtual MessageOpt MessageBoxAsk(QWidget *, const QString &, const QString &, const QList<MessageOpt> &) override
    {
        return {};
    };
    virtual void OpenURL(const QString &) override{};
};
