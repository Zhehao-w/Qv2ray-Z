find_package(OpenSSL 3 REQUIRED)
target_link_libraries(qv2ray_baselib wininet wsock32 ws2_32 user32 Rasapi32 Iphlpapi Dbghelp)

if(NOT VCPKG_TARGET_TRIPLET MATCHES "^x64-windows(-release)?$" OR NOT VCPKG_INSTALLED_DIR)
    message(FATAL_ERROR "Configure with the vcpkg toolchain and a supported Windows x64 triplet.")
endif()
set(qv2ray_dependency_bin "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/$<$<CONFIG:Debug>:debug/>bin")

# Qt reads its deployment paths in the install script.
install(CODE [[
    set(QT_DEPLOY_BIN_DIR ".")
    if(POLICY CMP0207)
        cmake_policy(SET CMP0207 NEW)
    endif()
]])

install(TARGETS qv2ray
    RUNTIME_DEPENDENCIES
        DIRECTORIES "${qv2ray_dependency_bin}" "$<TARGET_FILE_DIR:Qt6::Core>"
        PRE_EXCLUDE_REGEXES "^api-ms-" "^ext-ms-"
        POST_EXCLUDE_REGEXES "[/\\\\][Ww][Ii][Nn][Dd][Oo][Ww][Ss][/\\\\]" "[/\\\\][Qq][Tt]6[^/\\\\]*\\.dll$"
    RUNTIME DESTINATION .)

# The Qt OpenSSL plugin loads the libraries by name at run time. Install that
# pair explicitly even when the executable already links to it through curl.
install(FILES "${qv2ray_dependency_bin}/libssl-3-x64.dll" "${qv2ray_dependency_bin}/libcrypto-3-x64.dll" DESTINATION .)

qt_generate_deploy_app_script(
    TARGET qv2ray
    OUTPUT_SCRIPT qv2ray_deploy_script
    NO_TRANSLATIONS
    DEPLOY_TOOL_OPTIONS --force-openssl)
install(SCRIPT "${qv2ray_deploy_script}")
