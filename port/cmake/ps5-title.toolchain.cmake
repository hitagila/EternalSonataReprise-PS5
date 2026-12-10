# Eternal Sonata Reprise PS5 port - CMake toolchain for native PS5 titles.
#
#   cmake -S EternalSonataReprise -B out/ps5 -G Ninja \
#         -DCMAKE_TOOLCHAIN_FILE=port/cmake/ps5-title.toolchain.cmake ...
#
# Compiles with tools/ps5-clang (the target and flags of PS5_Vulkan's title
# tooling) and links executables with tools/ps5-title-link (PS5_Vulkan's
# title recipe: RADV linked statically, title conversion, fake signing).
# Everything is static: a title has no loader for our own shared libraries.

get_filename_component(PS5_PORT_DIR "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
get_filename_component(PS5_DEPS_DIR "${PS5_PORT_DIR}/../deps" ABSOLUTE)
set(PS5_PAYLOAD_SDK "${PS5_DEPS_DIR}/PS5_Vulkan/.deps/native/ps5-payload-sdk" CACHE PATH "")
set(PS5_RADV_INCLUDE "${PS5_DEPS_DIR}/PS5_Vulkan/.deps/native/radv-release/include" CACHE PATH "")

set(PS5 TRUE)
set(PROSPERO TRUE)

# The PS5 runs a FreeBSD 11 based kernel on Zen 2. CMake has no PS5 system,
# so FreeBSD gives UNIX; the projects check PS5 before UNIX.
set(CMAKE_SYSTEM_NAME FreeBSD)
set(CMAKE_SYSTEM_VERSION 11)
set(CMAKE_SYSTEM_PROCESSOR x86_64)
set(CMAKE_CROSSCOMPILING TRUE)

set(CMAKE_SYSROOT "${PS5_PAYLOAD_SDK}/target")
set(CMAKE_FIND_ROOT_PATH "${PS5_PAYLOAD_SDK}/target")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)

set(CMAKE_C_COMPILER "${PS5_PORT_DIR}/tools/ps5-clang")
set(CMAKE_CXX_COMPILER "${PS5_PORT_DIR}/tools/ps5-clang++")
set(CMAKE_ASM_COMPILER "${PS5_PORT_DIR}/tools/ps5-clang")
set(CMAKE_AR "${PS5_PAYLOAD_SDK}/bin/llvm-ar" CACHE FILEPATH "")
set(CMAKE_RANLIB "${PS5_PAYLOAD_SDK}/bin/llvm-ranlib" CACHE FILEPATH "")
set(CMAKE_C_COMPILER_AR "${CMAKE_AR}" CACHE FILEPATH "")
set(CMAKE_CXX_COMPILER_AR "${CMAKE_AR}" CACHE FILEPATH "")
set(CMAKE_C_COMPILER_RANLIB "${CMAKE_RANLIB}" CACHE FILEPATH "")
set(CMAKE_CXX_COMPILER_RANLIB "${CMAKE_RANLIB}" CACHE FILEPATH "")

# Configure checks compile, they never link: only the title link knows how.
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)

set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

set(_ps5_link "${PS5_PORT_DIR}/tools/ps5-title-link")
set(CMAKE_C_LINK_EXECUTABLE "${_ps5_link} <OBJECTS> -o <TARGET> <LINK_LIBRARIES> <LINK_FLAGS>")
set(CMAKE_CXX_LINK_EXECUTABLE "${_ps5_link} <OBJECTS> -o <TARGET> <LINK_LIBRARIES> <LINK_FLAGS>")
