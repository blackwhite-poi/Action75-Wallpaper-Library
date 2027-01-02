cmake_minimum_required(VERSION 3.20)
project(Action75LensMatrixAudio LANGUAGES CXX)

if(NOT MSVC OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
  message(FATAL_ERROR "Build Action75 Lens Matrix Audio with MSVC for Windows x64.")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

set(ACTION75_SDK_INCLUDE "" CACHE PATH "Directory containing Action75Wallpaper.h and Action75Wallpaper12.h")
set(ACTION75_SDK_VENDOR "" CACHE PATH "Directory containing nlohmann/json.hpp")
if(NOT ACTION75_SDK_INCLUDE OR NOT EXISTS "${ACTION75_SDK_INCLUDE}/Action75Wallpaper12.h")
  message(FATAL_ERROR "Set -DACTION75_SDK_INCLUDE=<dir containing Action75Wallpaper12.h>")
endif()
if(NOT ACTION75_SDK_VENDOR OR NOT EXISTS "${ACTION75_SDK_VENDOR}/nlohmann/json.hpp")
  message(FATAL_ERROR "Set -DACTION75_SDK_VENDOR=<dir containing nlohmann/json.hpp>")
endif()

add_executable(compile_shader src/compile_shader.cpp)
target_link_libraries(compile_shader PRIVATE d3dcompiler)

set(SHADER_OUTPUTS "")
function(compile_hlsl ENTRY PROFILE)
  set(OUT_CSO "${CMAKE_CURRENT_BINARY_DIR}/shaders/${ENTRY}.cso")
  add_custom_command(
    OUTPUT "${OUT_CSO}"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/shaders"
    COMMAND compile_shader "${CMAKE_CURRENT_SOURCE_DIR}/src/lens_matrix.hlsl" "${ENTRY}" "${PROFILE}" "${OUT_CSO}"
    DEPENDS compile_shader src/lens_matrix.hlsl
    VERBATIM
  )
  list(APPEND SHADER_OUTPUTS "${OUT_CSO}")
  set(SHADER_OUTPUTS "${SHADER_OUTPUTS}" PARENT_SCOPE)
endfunction()

compile_hlsl(ScreenVS vs_5_0)
compile_hlsl(BackgroundPS ps_5_0)
compile_hlsl(KeycapVS vs_5_0)
compile_hlsl(KeycapPS ps_5_0)
compile_hlsl(BloomDownPS ps_5_0)
compile_hlsl(BloomBlurPS ps_5_0)
compile_hlsl(CompositePS ps_5_0)

add_custom_target(lens_shaders DEPENDS ${SHADER_OUTPUTS})

add_library(wallpaper SHARED src/wallpaper.cpp)
add_dependencies(wallpaper lens_shaders)
set_target_properties(wallpaper PROPERTIES PREFIX "")
target_compile_definitions(wallpaper PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN ACTION75_WALLPAPER12_EXPORTS)
target_compile_options(wallpaper PRIVATE /utf-8)
target_include_directories(wallpaper PRIVATE
  "${ACTION75_SDK_INCLUDE}"
  "${ACTION75_SDK_VENDOR}"
  "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_link_libraries(wallpaper PRIVATE d3d12 ole32)

install(TARGETS wallpaper RUNTIME DESTINATION .)
install(FILES ${SHADER_OUTPUTS} DESTINATION shaders)
install(FILES
  pack/manifest.json
  pack/settings.json
  pack/layout.json
  pack/preview.png
  pack/nlohmann-json-LICENSE.txt
  DESTINATION .)
