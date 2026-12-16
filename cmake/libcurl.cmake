if(WIN32)
    set(CURL_LIBRARIES libcurl libssl libcrypto zlib)
endif()

find_package(CURL REQUIRED)

if(TARGET CURL::libcurl)
    get_target_property(_curl_include_dirs CURL::libcurl INTERFACE_INCLUDE_DIRECTORIES)
    if(_curl_include_dirs)
        list(APPEND CURL_INCLUDE_DIRS ${_curl_include_dirs})
    endif()
endif()

if(ANDROID)
    find_package(OpenSSL REQUIRED)
    set(CURL_LIBRARIES CURL::libcurl OpenSSL::SSL OpenSSL::Crypto)
endif()
