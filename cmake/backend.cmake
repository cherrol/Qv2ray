# Prefer upstream's CMake package config. Older distro packages (for example
# Ubuntu 22.04's gRPC 1.30) only ship pkg-config metadata; FindgRPC.cmake
# supplies the small target surface used below in that case.
find_package(gRPC CONFIG QUIET)
if(NOT gRPC_FOUND)
    find_package(gRPC MODULE REQUIRED)
endif()
# Prefer the Protobuf CMake package config (vcpkg/upstream), but fall back to
# CMake's FindProtobuf module for distro packages such as Debian's
# libprotobuf-dev, which does not install ProtobufConfig.cmake.
# Use the modern protobuf_generate() helper available in both paths;
# protobuf_generate_cpp() only exists in the module and in config packages
# explicitly built with protobuf_MODULE_COMPATIBLE=ON (off by default upstream
# and in Homebrew/vcpkg).
find_package(Protobuf CONFIG QUIET)
if(NOT Protobuf_FOUND)
    find_package(Protobuf MODULE REQUIRED)
endif()
protobuf_generate(
    OUT_VAR PROTO_GENERATED
    LANGUAGE cpp
    PROTOS "${CMAKE_SOURCE_DIR}/assets/v2ray_geosite.proto"
    IMPORT_DIRS "${CMAKE_SOURCE_DIR}/assets"
    )
set(PROTO_SRCS ${PROTO_GENERATED})
list(FILTER PROTO_SRCS INCLUDE REGEX "\\.pb\\.cc$")
list(FILTER PROTO_GENERATED INCLUDE REGEX "\\.pb\\.h$")
set(PROTO_HDRS ${PROTO_GENERATED})
# qv2ray_baselib directly compiles and uses protobuf-generated code as well as
# gRPC-generated code. Link protobuf explicitly: distro pkg-config metadata for
# grpc++ moves protobuf to Libs.private, so relying on transitive linkage leaves
# the final link without libprotobuf.
if(TARGET protobuf::libprotobuf)
    set(QV2RAY_PROTOBUF_LIBRARY protobuf::libprotobuf)
elseif(TARGET Protobuf::libprotobuf)
    set(QV2RAY_PROTOBUF_LIBRARY Protobuf::libprotobuf)
elseif(Protobuf_LIBRARIES)
    set(QV2RAY_PROTOBUF_LIBRARY ${Protobuf_LIBRARIES})
else()
    message(FATAL_ERROR "Protobuf was found without a linkable library")
endif()
set(QV2RAY_BACKEND_LIBRARY gRPC::grpc++ ${QV2RAY_PROTOBUF_LIBRARY})

set(API_PROTO "${CMAKE_SOURCE_DIR}/assets/v2ray_api.proto")
set(API_PROTO_PATH "${CMAKE_SOURCE_DIR}/assets")
set(API_PROTO_SRCS "${CMAKE_CURRENT_BINARY_DIR}/v2ray_api.pb.cc")
set(API_PROTO_HDRS "${CMAKE_CURRENT_BINARY_DIR}/v2ray_api.pb.h")
set(API_GRPC_SRCS "${CMAKE_CURRENT_BINARY_DIR}/v2ray_api.grpc.pb.cc")
set(API_GRPC_HDRS "${CMAKE_CURRENT_BINARY_DIR}/v2ray_api.grpc.pb.h")
add_custom_command(
    OUTPUT "${API_GRPC_SRCS}" "${API_GRPC_HDRS}" "${API_PROTO_HDRS}" "${API_PROTO_SRCS}"
    COMMAND protobuf::protoc
    ARGS --grpc_out "${CMAKE_CURRENT_BINARY_DIR}"
    --cpp_out "${CMAKE_CURRENT_BINARY_DIR}"
    -I "${API_PROTO_PATH}"
    --plugin=protoc-gen-grpc=$<TARGET_FILE:gRPC::grpc_cpp_plugin>
    "${API_PROTO}"
    DEPENDS "${API_PROTO}"
    )
