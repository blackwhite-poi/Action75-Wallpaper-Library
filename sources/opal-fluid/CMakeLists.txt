cmake_minimum_required(VERSION 3.20)
project(Action75OpalFluid LANGUAGES CXX)

if(NOT MSVC OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
  message(FATAL_ERROR "Build Action75 Opal Fluid with MSVC for Windows x64.")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

set(ACTION75_SDK_INCLUDE "${CMAKE_CURRENT_SOURCE_DIR}/../../../skills/action75-wallpaper-author/sdk" CACHE PATH "Public Action75 ABI headers")
set(ACTION75_SDK_VENDOR "${CMAKE_CURRENT_SOURCE_DIR}/../../../vendor-source/windows-native" CACHE PATH "Directory containing nlohmann/json.hpp")

if(NOT EXISTS "${ACTION75_SDK_INCLUDE}/Action75Wallpaper.h" OR NOT EXISTS "${ACTION75_SDK_INCLUDE}/Action75Wallpaper12.h")
  message(FATAL_ERROR "Set ACTION75_SDK_INCLUDE to the directory containing Action75 ABI headers.")
endif()
if(NOT EXISTS "${ACTION75_SDK_VENDOR}/nlohmann/json.hpp")
  message(FATAL_ERROR "Set ACTION75_SDK_VENDOR to the directory containing nlohmann/json.hpp.")
endif()

find_program(FXC fxc HINTS
  "C:/Program Files (x86)/Windows Kits/10/bin/${CMAKE_VS_WINDOWS_TARGET_PLATFORM_VERSION}/x64"
  "C:/Program Files (x86)/Windows Kits/10/bin/10.0.26100.0/x64"
  "C:/Program Files (x86)/Windows Kits/10/bin/10.0.22621.0/x64"
  REQUIRED)

set(SHADER_OUTPUTS)
function(add_hlsl_shader file entry profile)
  set(output "${CMAKE_CURRENT_BINARY_DIR}/shaders/${entry}.cso")
  add_custom_command(
    OUTPUT "${output}"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/shaders"
    COMMAND "${FXC}" /nologo /O3 /Ges /WX /T "${profile}" /E "${entry}"
            /Fo "${output}" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/${file}"
    DEPENDS "shaders/${file}" "shaders/Common.hlsli"
    VERBATIM)
  list(APPEND SHADER_OUTPUTS "${output}")
  set(SHADER_OUTPUTS "${SHADER_OUTPUTS}" PARENT_SCOPE)
endfunction()

add_hlsl_shader(OpalFluid.hlsl VS_Screen vs_5_0)
add_hlsl_shader(OpalFluid.hlsl PS_SeedDye ps_5_0)
add_hlsl_shader(OpalFluid.hlsl PS_AdvectVel ps_5_0)
add_hlsl_shader(OpalFluid.hlsl PS_Curl ps_5_0)
add_hlsl_shader(OpalFluid.hlsl PS_Vorticity ps_5_0)
add_hlsl_shader(OpalFluid.hlsl PS_Divergence ps_5_0)
add_hlsl_shader(OpalFluid.hlsl PS_Pressure ps_5_0)
add_hlsl_shader(OpalFluid.hlsl PS_GradSubtract ps_5_0)
add_hlsl_shader(OpalFluid.hlsl PS_AdvectDye ps_5_0)
add_hlsl_shader(OpalFluid.hlsl PS_ShadeFluid ps_5_0)
add_hlsl_shader(OpalFluid.hlsl PS_BloomDown ps_5_0)
add_hlsl_shader(OpalFluid.hlsl PS_BloomBlurH ps_5_0)
add_hlsl_shader(OpalFluid.hlsl PS_BloomBlurV ps_5_0)
add_hlsl_shader(OpalFluid.hlsl PS_Composite ps_5_0)

add_custom_target(opal_fluid_shaders DEPENDS ${SHADER_OUTPUTS})

add_library(wallpaper SHARED src/Wallpaper.cpp)
add_dependencies(wallpaper opal_fluid_shaders)
set_target_properties(wallpaper PROPERTIES PREFIX "")
target_compile_definitions(wallpaper PRIVATE
  ACTION75_WALLPAPER12_EXPORTS
  NOMINMAX
  WIN32_LEAN_AND_MEAN)
target_compile_options(wallpaper PRIVATE /W4 /utf-8)
target_include_directories(wallpaper PRIVATE
  src
  "${ACTION75_SDK_INCLUDE}"
  "${ACTION75_SDK_VENDOR}")
target_link_libraries(wallpaper PRIVATE d3d12)

install(TARGETS wallpaper RUNTIME DESTINATION .)
install(FILES ${SHADER_OUTPUTS} DESTINATION shaders)
install(FILES pack/manifest.json pack/settings.json DESTINATION .)
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/pack/preview.png")
  install(FILES pack/preview.png DESTINATION .)
endif()

include(CTest)
if(BUILD_TESTING)
  add_executable(sim_test tests/sim_test.cpp)
  target_include_directories(sim_test PRIVATE src "${ACTION75_SDK_VENDOR}")
  target_compile_definitions(sim_test PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
  target_compile_options(sim_test PRIVATE /W4 /utf-8)
  add_test(NAME opal_fluid_simulation_test COMMAND sim_test)

  add_executable(render_verify tests/render_verify.cpp)
  target_include_directories(render_verify PRIVATE "${ACTION75_SDK_INCLUDE}")
  target_compile_definitions(render_verify PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
  target_compile_options(render_verify PRIVATE /W4 /utf-8)
  target_link_libraries(render_verify PRIVATE d3d12 dxgi)
endif()
