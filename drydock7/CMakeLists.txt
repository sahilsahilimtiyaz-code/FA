cmake_minimum_required(VERSION 3.18)
project(drydock7_sdk LANGUAGES CXX)

add_library(drydock7_sdk INTERFACE)
target_include_directories(drydock7_sdk INTERFACE
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
  $<INSTALL_INTERFACE:include>
)
target_compile_features(drydock7_sdk INTERFACE cxx_std_17)

set(DRYDOCK7_MAP_JSON "${CMAKE_CURRENT_SOURCE_DIR}/assets/maps/drydock7_map.json" CACHE FILEPATH "DRYDOCK-7 level JSON")
set(DRYDOCK7_SHADER_DIR "${CMAKE_CURRENT_SOURCE_DIR}/shaders" CACHE PATH "DRYDOCK-7 OpenGL ES 3.0 GLSL shaders")

option(DRYDOCK7_BUILD_TESTS "Build DRYDOCK-7 C++17 unit tests" ON)
if(DRYDOCK7_BUILD_TESTS)
  add_executable(drydock7_test tests/drydock7_test.cpp)
  target_link_libraries(drydock7_test PRIVATE drydock7_sdk)
  target_compile_options(drydock7_test PRIVATE -Wall -Wextra -Werror)
endif()
