# Prefer a CMake package config (vcpkg and upstream curl builds), but fall back
# to CMake's FindCURL module for distro packages such as Debian's
# libcurl4-openssl-dev, which only ship curl-config and libcurl.pc.
find_package(CURL CONFIG QUIET)
if(NOT TARGET CURL::libcurl)
    find_package(CURL MODULE REQUIRED)
endif()
if(NOT TARGET CURL::libcurl)
    message(FATAL_ERROR "CURL was found without its CURL::libcurl imported target")
endif()
set(CURL_LIBRARIES CURL::libcurl)
