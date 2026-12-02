function(qv2ray_add_qtnodes)
    set(BUILD_SHARED_LIBS OFF)
    set(BUILD_TESTING OFF)
    set(USE_QT6 ON)
    set(QT_DIR "${Qt6_DIR}")
    add_subdirectory(3rdparty/QtNodes EXCLUDE_FROM_ALL)
endfunction()

qv2ray_add_qtnodes()
