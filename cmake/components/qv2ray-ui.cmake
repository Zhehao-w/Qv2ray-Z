set(QV2RAY_UI_COMMON_BASEDIR ${CMAKE_SOURCE_DIR}/src/ui/common)

set(QV2RAY_UI_COMMON_SOURCES
    # Common Utils
    ${QV2RAY_UI_COMMON_BASEDIR}/autolaunch/QvAutoLaunch.hpp
    ${QV2RAY_UI_COMMON_BASEDIR}/autolaunch/QvAutoLaunch.cpp
    ${QV2RAY_UI_COMMON_BASEDIR}/LogHighlighter.hpp
    ${QV2RAY_UI_COMMON_BASEDIR}/LogHighlighter.cpp
    # Message bus
    ${QV2RAY_UI_COMMON_BASEDIR}/QvMessageBus.hpp
    #
    ${QV2RAY_UI_COMMON_BASEDIR}/speedchart/speedwidget.cpp
    ${QV2RAY_UI_COMMON_BASEDIR}/speedchart/speedwidget.hpp
    )
