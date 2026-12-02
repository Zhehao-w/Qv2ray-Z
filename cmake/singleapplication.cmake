function(qv2ray_add_singleapplication)
    set(QT_DEFAULT_MAJOR_VERSION 6)
    set(QAPPLICATION_CLASS QApplication)
    add_subdirectory(3rdparty/SingleApplication EXCLUDE_FROM_ALL)
endfunction()

qv2ray_add_singleapplication()
