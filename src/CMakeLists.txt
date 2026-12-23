add_executable(
  tvox
  main.cpp
  App.cpp
  Asset.cpp
  LaunchOptions.cpp
  core/FileIo.cpp
  core/Logger.cpp
  systems/Systems.cpp
  graphics/Timestamps.cpp
  graphics/CookedShaderLibrary.cpp
  graphics/TextureHeap.cpp
  graphics/debug/ImGuiUI.cpp
  graphics/debug/ImGuiRenderer.cpp
  graphics/ModelLoad.cpp
  scene/Scene.cpp
  graphics/Renderer.cpp)

# Keep image decoding and mip generation fast in Debug scene launches. Xcode
# cannot express configuration-specific options on an individual source.
if(NOT CMAKE_GENERATOR STREQUAL "Xcode")
  set_source_files_properties(
    graphics/TextureHeap.cpp
    PROPERTIES
      COMPILE_OPTIONS
      "$<$<AND:$<CONFIG:Debug>,$<COMPILE_LANG_AND_ID:CXX,AppleClang,Clang,GNU>>:-O2>"
  )
endif()

target_link_libraries(
  tvox
  PRIVATE NoGraphicsAPI::NoGraphicsAPI
          NoGraphicsAPIUtility::utility
          SDL3::SDL3
          cgltf
          meshoptimizer
          imgui
          tomlplusplus::tomlplusplus
          yaml-cpp::yaml-cpp
          EnTT::EnTT
          spdlog::spdlog)

target_include_directories(
  tvox
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}
          ${PROJECT_SOURCE_DIR}/third_party/vendored
          ${PROJECT_SOURCE_DIR}/resources/shaders/passes)

include(TvoxResources)
tvox_configure_resources(tvox)
