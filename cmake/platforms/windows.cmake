find_package(OpenSSL REQUIRED)
target_link_libraries(qv2ray_baselib wininet wsock32 ws2_32 user32 Rasapi32 Iphlpapi OpenSSL::SSL OpenSSL::Crypto Dbghelp)

install(TARGETS qv2ray RUNTIME DESTINATION .)

if(QV2RAY_AUTO_DEPLOY)
    install(DIRECTORY ${CMAKE_BINARY_DIR}/winqt/ DESTINATION .)
endif()

set(APPS "\${CMAKE_INSTALL_PREFIX}/Qv2ray-Z.exe")

include(cmake/deployment.cmake)

if(QV2RAY_AUTO_DEPLOY)
    add_custom_command(TARGET qv2ray
        POST_BUILD
        COMMAND ${Qt5_DIR}/../../../bin/windeployqt "$<TARGET_FILE:qv2ray>" --compiler-runtime --no-translations --verbose 2 --dir ${CMAKE_BINARY_DIR}/winqt/)
endif()
