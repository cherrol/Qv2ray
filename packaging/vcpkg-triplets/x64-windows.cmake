set(VCPKG_TARGET_ARCHITECTURE x64)
set(VCPKG_CRT_LINKAGE dynamic)
set(VCPKG_LIBRARY_LINKAGE dynamic)

# The project's Windows release toolchain is the VS 2022 v143 toolset.
# Do not silently switch to a newer compiler when several VS versions are present.
set(VCPKG_PLATFORM_TOOLSET v143)
set(VCPKG_CMAKE_GENERATOR "Visual Studio 17 2022")
