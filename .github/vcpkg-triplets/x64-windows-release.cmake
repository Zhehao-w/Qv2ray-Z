set(VCPKG_TARGET_ARCHITECTURE x64)
set(VCPKG_CRT_LINKAGE dynamic)
set(VCPKG_LIBRARY_LINKAGE dynamic)
set(VCPKG_BUILD_TYPE release)

file(READ "${CMAKE_CURRENT_LIST_DIR}/../release-dependencies.json" toolchain_pins)
set(VCPKG_PLATFORM_TOOLSET v143)
string(JSON VCPKG_PLATFORM_TOOLSET_VERSION GET "${toolchain_pins}" windows_toolchain msvc_toolset)
