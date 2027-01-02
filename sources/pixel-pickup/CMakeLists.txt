cmake_minimum_required(VERSION 3.20)
project(Action75LensPickup LANGUAGES CXX)

if(NOT MSVC OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
  message(FATAL_ERROR "Build Action75 Lens Pickup with MSVC for Windows x64 (or see README.md for MinGW g++).")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

set(ACTION75_SDK_INCLUDE "" CACHE PATH "Directory containing Action75Wallpaper.h")
set(ACTION75_SDK_VENDOR "" CACHE PATH "Directory containing nlohmann/json.hpp")
if(NOT ACTION75_SDK_INCLUDE OR NOT EXISTS "${ACTION75_SDK_INCLUDE}/Action75Wallpaper.h")
  message(FATAL_ERROR "Set -DACTION75_SDK_INCLUDE=<dir containing Action75Wallpaper.h>")
endif()
if(NOT ACTION75_SDK_VENDOR OR NOT EXISTS "${ACTION75_SDK_VENDOR}/nlohmann/json.hpp")
  message(FATAL_ERROR "Set -DACTION75_SDK_VENDOR=<dir containing nlohmann/json.hpp>")
endif()

add_executable(compile_shaders tools/compile_shaders.cpp)

set(SHADER_DIR "${CMAKE_CURRENT_BINARY_DIR}/shaders")
set(SHADER_VS "${SHADER_DIR}/rift-vs.cso")
set(SHADER_PS "${SHADER_DIR}/rift-ps.cso")
add_custom_command(
  OUTPUT "${SHADER_VS}" "${SHADER_PS}"
  COMMAND compile_shaders "${CMAKE_CURRENT_SOURCE_DIR}/shaders/lens-pickup.hlsl" "${SHADER_DIR}"
  DEPENDS compile_shaders shaders/lens-pickup.hlsl
  VERBATIM
)
add_custom_target(pickup_shaders DEPENDS "${SHADER_VS}" "${SHADER_PS}")

add_library(wallpaper SHARED
  engine/pickup.cpp
  engine/pickup.def
  engine/wasapi_guids_msvc.cpp)
add_dependencies(wallpaper pickup_shaders)
set_target_properties(wallpaper PROPERTIES PREFIX "")
target_compile_options(wallpaper PRIVATE /utf-8)
target_include_directories(wallpaper PRIVATE
  "${ACTION75_SDK_INCLUDE}"
  "${ACTION75_SDK_VENDOR}"
  "${CMAKE_CURRENT_SOURCE_DIR}/engine")
target_link_libraries(wallpaper PRIVATE d3d11 ole32 uuid)

install(TARGETS wallpaper RUNTIME DESTINATION .)
install(FILES "${SHADER_VS}" "${SHADER_PS}" DESTINATION shaders)
install(FILES
  pack/manifest.json
  pack/settings.json
  pack/cover.jpg
  pack/NOTICE.txt
  DESTINATION .)
