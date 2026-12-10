# Optional ReXGlue SDK glue. Only configured when the SDK's targets exist, so
# add_subdirectory this after find_package(rexglue) / the SDK's own targets.
cmake_minimum_required(VERSION 3.20)
if(NOT CMAKE_PROJECT_NAME)
  project(rcomp_rexglue LANGUAGES C CXX)
endif()

if(TARGET rex::runtime)
  set(_rcomp_rex_target rex::runtime)
elseif(TARGET rex::rexruntime)
  set(_rcomp_rex_target rex::rexruntime)
else()
  message(STATUS "rcomp_rexglue: ReXGlue SDK targets not found, adapter skipped")
  return()
endif()

if(NOT TARGET rcomp::rcomp)
  add_subdirectory(${CMAKE_CURRENT_LIST_DIR}/../../client ${CMAKE_CURRENT_BINARY_DIR}/rcomp)
endif()

add_library(rcomp_rexglue STATIC src/companion.cpp)
add_library(rcomp::rexglue ALIAS rcomp_rexglue)
target_include_directories(rcomp_rexglue PUBLIC ${CMAKE_CURRENT_LIST_DIR}/include)
target_compile_features(rcomp_rexglue PUBLIC cxx_std_23)
target_link_libraries(rcomp_rexglue PUBLIC rcomp::rcomp ${_rcomp_rex_target})
