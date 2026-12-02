set(SUBSCRIPTION_PLUGIN_TARGET QvPlugin-BuiltinSubscriptionSupport)

set(BUILTIN_SUBSCRIPTION_PLUGIN_SOURCES
    ${CMAKE_CURRENT_LIST_DIR}/BuiltinSubscriptionAdapter.cpp
    ${CMAKE_CURRENT_LIST_DIR}/BuiltinSubscriptionAdapter.hpp
    ${CMAKE_CURRENT_LIST_DIR}/core/SubscriptionAdapter.cpp
    ${CMAKE_CURRENT_LIST_DIR}/core/SubscriptionAdapter.hpp
    )
# Subscription parsing is first-party functionality. Build it as in-process
# object code instead of a native runtime-loaded plugin. Shared plugin interface
# headers are moc-owned by qv2ray_baselib and are not regenerated here.
add_library(${SUBSCRIPTION_PLUGIN_TARGET} OBJECT
    ${BUILTIN_SUBSCRIPTION_PLUGIN_SOURCES}
    )

target_include_directories(${SUBSCRIPTION_PLUGIN_TARGET} PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_include_directories(${SUBSCRIPTION_PLUGIN_TARGET} PRIVATE ${CMAKE_SOURCE_DIR}/3rdparty/QJsonStruct)
target_include_directories(${SUBSCRIPTION_PLUGIN_TARGET} PRIVATE ${QVPLUGIN_INTERFACE_INCLUDE_DIR})
target_include_directories(${SUBSCRIPTION_PLUGIN_TARGET} PRIVATE ${CMAKE_CURRENT_LIST_DIR})
target_include_directories(${SUBSCRIPTION_PLUGIN_TARGET} PRIVATE ${CMAKE_CURRENT_LIST_DIR}/../common)

target_link_libraries(${SUBSCRIPTION_PLUGIN_TARGET}
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets)

target_sources(qv2ray_baselib PRIVATE $<TARGET_OBJECTS:${SUBSCRIPTION_PLUGIN_TARGET}>)
