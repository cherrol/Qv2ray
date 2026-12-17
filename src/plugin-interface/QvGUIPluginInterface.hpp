#pragma once

#include "QvPlugin/Gui/QvGUIPluginInterface.hpp"

namespace Qv2rayPlugin
{
    template<typename T>
    inline bool GetProperty(const T *object, const char *name)
    {
        return object && object->property(name).toBool();
    }

    // The built-in editors predate v5's Load()/Store() interface.  Keep their
    // small JSON-facing contract here instead of duplicating 18 UI classes.
    class QvPluginEditor : public Gui::PluginProtocolEditor
    {
      public:
        using Gui::PluginProtocolEditor::PluginProtocolEditor;
        ~QvPluginEditor() override = default;

        void Load() final
        {
            isLoading = true;
            SetContent(settings.toJson());
            isLoading = false;
        }
        void Store() final
        {
            settings = IOProtocolSettings(GetContent());
        }

        virtual void SetHostAddress(const QString &, int) {}
        virtual QPair<QString, int> GetHostAddress() const
        {
            return {};
        }
        virtual void SetContent(const QJsonObject &) = 0;
        virtual const QJsonObject GetContent() const = 0;

      protected:
        bool isLoading = false;
        QJsonObject content;

        friend class ::InboundEditor;
        friend class ::OutboundEditor;
    };

    class QvPluginSettingsWidget : public Gui::PluginSettingsWidget
    {
      public:
        using Gui::PluginSettingsWidget::PluginSettingsWidget;
        ~QvPluginSettingsWidget() override = default;

        void Load() final
        {
            SetSettings(settings);
        }
        void Store() final
        {
            settings = GetSettings();
        }
        virtual void SetSettings(const QJsonObject &) {}
        virtual QJsonObject GetSettings()
        {
            return {};
        }
    };

    using QvPluginMainWindowWidget = Gui::PluginMainWindowWidget;
} // namespace Qv2rayPlugin

#define PLUGIN_EDITOR_LOADING_SCOPE(SCOPE)                                                                                                         \
    {                                                                                                                                              \
        const bool wasLoading = isLoading;                                                                                                         \
        SCOPE;                                                                                                                                     \
        isLoading = wasLoading;                                                                                                                    \
    }

#define PLUGIN_EDITOR_LOADING_GUARD if (isLoading) return;
