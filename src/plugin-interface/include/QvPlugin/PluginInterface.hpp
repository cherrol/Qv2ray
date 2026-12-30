#pragma once

#include "QvPlugin/Common/QvPluginBase.hpp"
#include "QvPlugin/Connections/ConnectionsBase.hpp"
#include "QvPlugin/Handlers/EventHandler.hpp"
#include "QvPlugin/Handlers/IProfilePreprocessor.hpp"
#include "QvPlugin/Handlers/KernelHandler.hpp"
#include "QvPlugin/Handlers/LatencyTestHandler.hpp"
#include "QvPlugin/Handlers/OutboundHandler.hpp"
#include "QvPlugin/Handlers/SubscriptionHandler.hpp"
#include "QvPlugin/Utils/INetworkRequestHelper.hpp"

#include <QDir>

namespace qxrayBase::Plugin
{
    class PluginManagerCore;
} // namespace qxrayBase::Plugin

#define qxrayInterface_IID "com.github.qxray.qxrayPluginInterface"

namespace qxrayPlugin
{
    using namespace qxrayPlugin::Outbound;
    using namespace qxrayPlugin::Kernel;
    using namespace qxrayPlugin::Event;
    using namespace qxrayPlugin::Subscription;
    using namespace qxrayPlugin::Latency;

    template<typename>
    class qxrayInterface;

    namespace Gui
    {
        class qxrayGUIInterface;
    }

    ///
    /// \brief The qxrayInterfaceImpl class is the main entry for every qxray plugins.
    ///
    class qxrayInterfaceImpl
    {
        friend class qxrayBase::Plugin::PluginManagerCore;
        template<typename>
        friend class qxrayPlugin::qxrayInterface;

      public:
        /// \internal
        const int QvPluginInterfaceVersion = qxray_PLUGIN_INTERFACE_VERSION;
        virtual ~qxrayInterfaceImpl() = default;

        ///
        /// \brief GetMetadata gets metadata of a plugin
        /// \return A QvPluginMetadata structure containing plugin information
        ///
        virtual const QvPluginMetadata GetMetadata() const = 0;

        ///
        /// \brief InitializePlugin should be reimplemented by the plugin writer, this is called only once when
        /// a plugin is found and loaded after a checking for interface version.
        /// A plugin should initialize its outboundHandler, eventHandler, kernelInterface, subscriptionInterface accordingly.
        /// In case of a GUI plugin, the guiInterface should also be initialized.
        /// \return a boolean value indicating if the initialization succeeds.
        ///
        virtual bool InitializePlugin() = 0;

        virtual std::shared_ptr<qxrayPlugin::Outbound::IOutboundProcessor> OutboundHandler() const final
        {
            return m_OutboundHandler;
        }
        virtual std::shared_ptr<qxrayPlugin::Event::IEventHandler> EventHandler() const final
        {
            return m_EventHandler;
        }
        virtual std::shared_ptr<qxrayPlugin::Kernel::IKernelHandler> KernelInterface() const final
        {
            return m_KernelInterface;
        }
        virtual std::shared_ptr<qxrayPlugin::Subscription::IPluginSubscriptionInterface> SubscriptionAdapter() const final
        {
            return m_SubscriptionInterface;
        }
        virtual std::shared_ptr<qxrayPlugin::Latency::ILatencyHandler> LatencyTestHandler() const final
        {
            return m_LatencyTestHandler;
        }
        virtual std::shared_ptr<qxrayPlugin::Profile::IProfilePreprocessor> ProfilePreprocessor() const final
        {
            return m_ProfilePreprocessor;
        }
        virtual Gui::qxrayGUIInterface *GetGUIInterface() const final
        {
            return m_GUIInterface;
        }
        virtual QJsonObject GetSettings() const final
        {
            return m_Settings;
        }
        virtual QJsonValue GetHostContext(const QString &key) const final
        {
            return m_PluginHostContext.value(key);
        }

        ///
        /// \brief A signal that'll be connected to qxray to provide logging function
        ///
        virtual void PluginLog(QString) = 0;

        ///
        /// \brief PluginErrorMessageBox shows an error messagebox to the user with title and message.
        /// \param title The title of that messagebox
        /// \param message The content of message
        ///
        virtual void PluginErrorMessageBox(QString title, QString message) = 0;

        ///
        /// \brief SettingsUpdated will be called by qxray once the plugin setting is updated.
        ///
        virtual void SettingsUpdated() = 0;

        QDir WorkingDirectory()
        {
            return m_WorkingDirectory;
        }

        /// \internal
        /// Host-side environment injection. Non-virtual and inline so the v5
        /// interface layout and vtable stay unchanged for existing plugins.
        void SetHostEnvironment(const QDir &workingDirectory, const QJsonObject &settings,
                                qxrayPlugin::Connections::IProfileManager *profileManager,
                                qxrayPlugin::Utils::INetworkRequestHelper *networkRequestHelper,
                                const QJsonObject &hostContext)
        {
            m_WorkingDirectory = workingDirectory;
            m_Settings = settings;
            m_ProfileManager = profileManager;
            m_NetworkRequestHelper = networkRequestHelper;
            m_PluginHostContext = hostContext;
            // Plugins initialize their GUI interface in InitializePlugin().
            // Reset first so an old/partially initialized plugin never exposes
            // an uninitialized pointer to the host.
            m_GUIInterface = nullptr;
        }

        /// \internal
        void SetPluginSettings(const QJsonObject &settings)
        {
            m_Settings = settings;
        }

      protected:
        QJsonObject m_Settings;
        QDir m_WorkingDirectory;

        std::shared_ptr<qxrayPlugin::Profile::IProfilePreprocessor> m_ProfilePreprocessor;
        std::shared_ptr<qxrayPlugin::Outbound::IOutboundProcessor> m_OutboundHandler;
        std::shared_ptr<qxrayPlugin::Event::IEventHandler> m_EventHandler;
        std::shared_ptr<qxrayPlugin::Kernel::IKernelHandler> m_KernelInterface;
        std::shared_ptr<qxrayPlugin::Subscription::IPluginSubscriptionInterface> m_SubscriptionInterface;
        std::shared_ptr<qxrayPlugin::Latency::ILatencyHandler> m_LatencyTestHandler;

        // Not defined as a shared_ptr since not all plugins need QtGui
        Gui::qxrayGUIInterface *m_GUIInterface = nullptr;

      private:
        qxrayPlugin::Connections::IProfileManager *m_ProfileManager = nullptr;
        qxrayPlugin::Utils::INetworkRequestHelper *m_NetworkRequestHelper = nullptr;
        QJsonObject m_PluginHostContext = {};
    };

    template<class Impl>
    class qxrayInterface : public qxrayInterfaceImpl
    {
      public:
        static inline Impl *PluginInstance;
        static void Log(const QString &msg)
        {
            PluginInstance->PluginLog(msg);
        }
        static void ShowMessageBox(const QString &title, const QString &message)
        {
            PluginInstance->PluginErrorMessageBox(title, message);
        }

        static qxrayPlugin::Connections::IProfileManager *ProfileManager()
        {
            return PluginInstance ? PluginInstance->m_ProfileManager : nullptr;
        }

        static qxrayPlugin::Utils::INetworkRequestHelper *NetworkRequestHelper()
        {
            return PluginInstance ? PluginInstance->m_NetworkRequestHelper : nullptr;
        }

      protected:
        explicit qxrayInterface(Impl *impl) : qxrayInterfaceImpl()
        {
            PluginInstance = impl;
        }
    };
} // namespace qxrayPlugin

#define qxray_PLUGIN(CLASS)                                                                                                                                             \
    Q_INTERFACES(qxrayPlugin::qxrayInterfaceImpl)                                                                                                                      \
    Q_PLUGIN_METADATA(IID qxrayInterface_IID)                                                                                                                           \
  public:                                                                                                                                                                \
    explicit CLASS() : QObject(), qxrayInterface(this){};                                                                                                               \
    ~CLASS(){};                                                                                                                                                          \
                                                                                                                                                                         \
    Q_SIGNAL void PluginLog(QString) override;                                                                                                                           \
    Q_SIGNAL void PluginErrorMessageBox(QString, QString) override;

QT_BEGIN_NAMESPACE
Q_DECLARE_INTERFACE(qxrayPlugin::qxrayInterfaceImpl, qxrayInterface_IID)
QT_END_NAMESPACE
