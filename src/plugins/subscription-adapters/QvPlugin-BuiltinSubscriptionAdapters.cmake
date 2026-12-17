set(SUBSCRIPTION_PLUGIN_TARGET QvPlugin-BuiltinSubscriptionSupport)

set(BUILTIN_SUBSCRIPTION_PLUGIN_SOURCES
    ${CMAKE_CURRENT_LIST_DIR}/BuiltinSubscriptionAdapter.cpp
    ${CMAKE_CURRENT_LIST_DIR}/BuiltinSubscriptionAdapter.hpp
    ${CMAKE_CURRENT_LIST_DIR}/core/SubscriptionAdapter.cpp
    ${CMAKE_CURRENT_LIST_DIR}/core/SubscriptionAdapter.hpp
    ${CMAKE_CURRENT_LIST_DIR}/core/ClashSubscriptionDecoder.cpp
    )
list(APPEND PLUGIN_TRANSLATION_SOURCES ${BUILTIN_SUBSCRIPTION_PLUGIN_SOURCES})

qv2ray_add_plugin(${SUBSCRIPTION_PLUGIN_TARGET}
    STATIC NO_INSTALL
    CLASS_NAME InternalSubscriptionSupportPlugin
    )

target_sources(${SUBSCRIPTION_PLUGIN_TARGET} PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/resx.qrc
    ${BUILTIN_SUBSCRIPTION_PLUGIN_SOURCES}
    )
target_include_directories(${SUBSCRIPTION_PLUGIN_TARGET} PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}
    ${CMAKE_CURRENT_LIST_DIR}/../common
    ${CMAKE_SOURCE_DIR}/src
    ${CMAKE_SOURCE_DIR}/src/plugin-interface
    )
target_link_libraries(${SUBSCRIPTION_PLUGIN_TARGET} PRIVATE yaml-cpp::yaml-cpp)
