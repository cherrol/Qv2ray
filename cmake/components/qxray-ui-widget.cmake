set(qxray_QWIDGETS_UI_BASEDIR ${CMAKE_SOURCE_DIR}/src/ui/widgets)
add_definitions(-DQAPPLICATION_CLASS=QApplication)

set(_qxray_UI_FORMS
    ${qxray_QWIDGETS_UI_BASEDIR}/editors/w_OutboundEditor.ui
    ${qxray_QWIDGETS_UI_BASEDIR}/editors/w_InboundEditor.ui
    ${qxray_QWIDGETS_UI_BASEDIR}/editors/w_JsonEditor.ui
    ${qxray_QWIDGETS_UI_BASEDIR}/editors/w_RoutesEditor.ui
    ${qxray_QWIDGETS_UI_BASEDIR}/editors/w_ChainSha256Editor.ui
    #
    ${qxray_QWIDGETS_UI_BASEDIR}/widgets/StreamSettingsWidget.ui
    ${qxray_QWIDGETS_UI_BASEDIR}/widgets/ConnectionInfoWidget.ui
    ${qxray_QWIDGETS_UI_BASEDIR}/widgets/ConnectionItemWidget.ui
    ${qxray_QWIDGETS_UI_BASEDIR}/widgets/RouteSettingsMatrix.ui
    ${qxray_QWIDGETS_UI_BASEDIR}/widgets/InboundSettingsWidget.ui
    ${qxray_QWIDGETS_UI_BASEDIR}/widgets/ConnectionSettingsWidget.ui
    ${qxray_QWIDGETS_UI_BASEDIR}/widgets/DnsSettingsWidget.ui
    #
    ${qxray_QWIDGETS_UI_BASEDIR}/windows/w_GroupManager.ui
    ${qxray_QWIDGETS_UI_BASEDIR}/windows/w_ImportConfig.ui
    ${qxray_QWIDGETS_UI_BASEDIR}/windows/w_MainWindow.ui
    ${qxray_QWIDGETS_UI_BASEDIR}/windows/w_PreferencesWindow.ui
    ${qxray_QWIDGETS_UI_BASEDIR}/windows/w_PluginManager.ui
    ${qxray_QWIDGETS_UI_BASEDIR}/windows/w_ScreenShot_Core.ui
    #
    ${qxray_QWIDGETS_UI_BASEDIR}/widgets/complex/ChainEditorWidget.ui
    ${qxray_QWIDGETS_UI_BASEDIR}/widgets/complex/RoutingEditorWidget.ui
    )

set(_qxray_UI_NODEEDITOR_SOURCES
    # NodeEditor Models
    ${qxray_QWIDGETS_UI_BASEDIR}/node/NodeBase.hpp
    ${qxray_QWIDGETS_UI_BASEDIR}/node/NodeBase.cpp
    ${qxray_QWIDGETS_UI_BASEDIR}/node/NodeDispatcher.hpp
    ${qxray_QWIDGETS_UI_BASEDIR}/node/NodeDispatcher.cpp
    ${qxray_QWIDGETS_UI_BASEDIR}/node/models/InboundNodeModel.hpp
    ${qxray_QWIDGETS_UI_BASEDIR}/node/models/InboundNodeModel.cpp
    ${qxray_QWIDGETS_UI_BASEDIR}/node/models/OutboundNodeModel.hpp
    ${qxray_QWIDGETS_UI_BASEDIR}/node/models/OutboundNodeModel.cpp
    ${qxray_QWIDGETS_UI_BASEDIR}/node/models/RuleNodeModel.hpp
    ${qxray_QWIDGETS_UI_BASEDIR}/node/models/RuleNodeModel.cpp
    ${qxray_QWIDGETS_UI_BASEDIR}/node/models/ChainOutboundNodeModel.cpp
    ${qxray_QWIDGETS_UI_BASEDIR}/node/models/ChainOutboundNodeModel.hpp
    # NodeEditor Widgets
    ${qxray_QWIDGETS_UI_BASEDIR}/node/widgets/RuleWidget.cpp
    ${qxray_QWIDGETS_UI_BASEDIR}/node/widgets/RuleWidget.hpp
    ${qxray_QWIDGETS_UI_BASEDIR}/node/widgets/RuleWidget.ui
    ${qxray_QWIDGETS_UI_BASEDIR}/node/widgets/InboundOutboundWidget.cpp
    ${qxray_QWIDGETS_UI_BASEDIR}/node/widgets/InboundOutboundWidget.hpp
    ${qxray_QWIDGETS_UI_BASEDIR}/node/widgets/InboundOutboundWidget.ui
    ${qxray_QWIDGETS_UI_BASEDIR}/node/widgets/ChainWidget.cpp
    ${qxray_QWIDGETS_UI_BASEDIR}/node/widgets/ChainWidget.hpp
    ${qxray_QWIDGETS_UI_BASEDIR}/node/widgets/ChainWidget.ui
    ${qxray_QWIDGETS_UI_BASEDIR}/node/widgets/BalancerWidget.cpp
    ${qxray_QWIDGETS_UI_BASEDIR}/node/widgets/BalancerWidget.hpp
    ${qxray_QWIDGETS_UI_BASEDIR}/node/widgets/BalancerWidget.ui
    ${qxray_QWIDGETS_UI_BASEDIR}/node/widgets/ChainOutboundWidget.cpp
    ${qxray_QWIDGETS_UI_BASEDIR}/node/widgets/ChainOutboundWidget.hpp
    ${qxray_QWIDGETS_UI_BASEDIR}/node/widgets/ChainOutboundWidget.ui
    )

set(_qxray_UI_SOURCES
    # Style Manager
    ${qxray_QWIDGETS_UI_BASEDIR}/qxrayWidgetApplication.cpp
    ${qxray_QWIDGETS_UI_BASEDIR}/qxrayWidgetApplication.hpp
    ${qxray_QWIDGETS_UI_BASEDIR}/common/WidgetUIBase.hpp
    ${qxray_QWIDGETS_UI_BASEDIR}/common/QJsonModel.hpp
    ${qxray_QWIDGETS_UI_BASEDIR}/common/QJsonModel.cpp
    ${qxray_QWIDGETS_UI_BASEDIR}/styles/StyleManager.cpp
    ${qxray_QWIDGETS_UI_BASEDIR}/styles/StyleManager.hpp
    ${qxray_QWIDGETS_UI_BASEDIR}/styles/PineJadeTheme.cpp
    ${qxray_QWIDGETS_UI_BASEDIR}/styles/PineJadeTheme.hpp
    # Models
    ${qxray_QWIDGETS_UI_BASEDIR}/models/ConnectionModelHelper.cpp
    ${qxray_QWIDGETS_UI_BASEDIR}/models/ConnectionModelHelper.hpp
    # UI Widgets
    ${qxray_QWIDGETS_UI_BASEDIR}/widgets/ConnectionInfoWidget.hpp
    ${qxray_QWIDGETS_UI_BASEDIR}/widgets/ConnectionInfoWidget.cpp
    ${qxray_QWIDGETS_UI_BASEDIR}/widgets/QvAutoCompleteTextEdit.hpp
    ${qxray_QWIDGETS_UI_BASEDIR}/widgets/QvAutoCompleteTextEdit.cpp
    ${qxray_QWIDGETS_UI_BASEDIR}/widgets/RouteSettingsMatrix.hpp
    ${qxray_QWIDGETS_UI_BASEDIR}/widgets/RouteSettingsMatrix.cpp
    ${qxray_QWIDGETS_UI_BASEDIR}/widgets/ConnectionSettingsWidget.hpp
    ${qxray_QWIDGETS_UI_BASEDIR}/widgets/ConnectionSettingsWidget.cpp
    ${qxray_QWIDGETS_UI_BASEDIR}/widgets/ConnectionItemWidget.hpp
    ${qxray_QWIDGETS_UI_BASEDIR}/widgets/ConnectionItemWidget.cpp
    ${qxray_QWIDGETS_UI_BASEDIR}/widgets/StreamSettingsWidget.hpp
    ${qxray_QWIDGETS_UI_BASEDIR}/widgets/StreamSettingsWidget.cpp
    ${qxray_QWIDGETS_UI_BASEDIR}/widgets/InboundSettingsWidget.cpp
    ${qxray_QWIDGETS_UI_BASEDIR}/widgets/InboundSettingsWidget.hpp
    ${qxray_QWIDGETS_UI_BASEDIR}/widgets/DnsSettingsWidget.cpp
    ${qxray_QWIDGETS_UI_BASEDIR}/widgets/DnsSettingsWidget.hpp
    ${qxray_QWIDGETS_UI_BASEDIR}/widgets/CertificateItemWidget.ui
    # Complex Widgets
    ${qxray_QWIDGETS_UI_BASEDIR}/widgets/complex/ChainEditorWidget.cpp
    ${qxray_QWIDGETS_UI_BASEDIR}/widgets/complex/ChainEditorWidget.hpp
    ${qxray_QWIDGETS_UI_BASEDIR}/widgets/complex/RoutingEditorWidget.cpp
    ${qxray_QWIDGETS_UI_BASEDIR}/widgets/complex/RoutingEditorWidget.hpp
    # Editors
    ${qxray_QWIDGETS_UI_BASEDIR}/editors/w_InboundEditor.cpp
    ${qxray_QWIDGETS_UI_BASEDIR}/editors/w_InboundEditor.hpp
    ${qxray_QWIDGETS_UI_BASEDIR}/editors/w_JsonEditor.cpp
    ${qxray_QWIDGETS_UI_BASEDIR}/editors/w_JsonEditor.hpp
    ${qxray_QWIDGETS_UI_BASEDIR}/editors/w_OutboundEditor.cpp
    ${qxray_QWIDGETS_UI_BASEDIR}/editors/w_OutboundEditor.hpp
    ${qxray_QWIDGETS_UI_BASEDIR}/editors/w_RoutesEditor.hpp
    ${qxray_QWIDGETS_UI_BASEDIR}/editors/w_RoutesEditor.cpp
    ${qxray_QWIDGETS_UI_BASEDIR}/editors/w_ChainSha256Editor.hpp
    ${qxray_QWIDGETS_UI_BASEDIR}/editors/w_ChainSha256Editor.cpp
    # Windows
    ${qxray_QWIDGETS_UI_BASEDIR}/windows/w_ImportConfig.hpp
    ${qxray_QWIDGETS_UI_BASEDIR}/windows/w_ImportConfig.cpp
    ${qxray_QWIDGETS_UI_BASEDIR}/windows/w_MainWindow.hpp
    ${qxray_QWIDGETS_UI_BASEDIR}/windows/w_MainWindow.cpp
    ${qxray_QWIDGETS_UI_BASEDIR}/windows/w_MainWindow_extra.cpp
    ${qxray_QWIDGETS_UI_BASEDIR}/windows/w_PreferencesWindow.hpp
    ${qxray_QWIDGETS_UI_BASEDIR}/windows/w_PreferencesWindow.cpp
    ${qxray_QWIDGETS_UI_BASEDIR}/windows/w_PluginManager.hpp
    ${qxray_QWIDGETS_UI_BASEDIR}/windows/w_PluginManager.cpp
    ${qxray_QWIDGETS_UI_BASEDIR}/windows/w_ScreenShot_Core.hpp
    ${qxray_QWIDGETS_UI_BASEDIR}/windows/w_ScreenShot_Core.cpp
    ${qxray_QWIDGETS_UI_BASEDIR}/windows/w_GroupManager.hpp
    ${qxray_QWIDGETS_UI_BASEDIR}/windows/w_GroupManager.cpp
    )

set(qxray_UI_WIDGET_SOURCES ${_qxray_UI_FORMS} ${_qxray_UI_SOURCES} ${_qxray_UI_NODEEDITOR_SOURCES})
