# Fallback for distributions whose gRPC development package predates the
# upstream CMake config files (Ubuntu 22.04 ships gRPC 1.30). Prefer the
# upstream gRPC config when it is available; backend.cmake only asks for the
# C++ library and the protoc gRPC plugin target.
find_package(PkgConfig QUIET)
if(PkgConfig_FOUND)
    pkg_check_modules(GRPC_PC QUIET IMPORTED_TARGET grpc++)
endif()

find_program(gRPC_GRPC_CPP_PLUGIN_EXECUTABLE NAMES grpc_cpp_plugin)

include(FindPackageHandleStandardArgs)
find_package_handle_standard_args(gRPC
    REQUIRED_VARS GRPC_PC_LINK_LIBRARIES GRPC_PC_INCLUDE_DIRS gRPC_GRPC_CPP_PLUGIN_EXECUTABLE
    VERSION_VAR GRPC_PC_VERSION)

if(gRPC_FOUND AND NOT TARGET gRPC::grpc++)
    add_library(gRPC::grpc++ INTERFACE IMPORTED)
    set_target_properties(gRPC::grpc++ PROPERTIES
        INTERFACE_LINK_LIBRARIES PkgConfig::GRPC_PC)
endif()
if(gRPC_FOUND AND NOT TARGET gRPC::grpc_cpp_plugin)
    add_executable(gRPC::grpc_cpp_plugin IMPORTED)
    set_target_properties(gRPC::grpc_cpp_plugin PROPERTIES
        IMPORTED_LOCATION "${gRPC_GRPC_CPP_PLUGIN_EXECUTABLE}")
endif()
