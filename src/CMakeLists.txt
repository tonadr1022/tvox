add_executable(
  tvox
  main.cpp
  App.cpp
  LaunchOptions.cpp
  core/FileIo.cpp
  core/Logger.cpp
  platform/Window.cpp
  graphics/Renderer.cpp
  graphics/RendererModel.cpp
  graphics/ShaderPackage.cpp
  graphics/TextureHeap.cpp
  graphics/debug/ImGuiUI.cpp
  graphics/debug/ImGuiRenderer.cpp
  graphics/ModelLoad.cpp
  scene/Scene.cpp)

# Keep image decoding and mip generation fast in Debug scene launches.
set_source_files_properties(graphics/TextureHeap.cpp PROPERTIES
  COMPILE_OPTIONS "$<$<AND:$<CONFIG:Debug>,$<COMPILE_LANG_AND_ID:CXX,AppleClang,Clang,GNU>>:-O2>")

target_link_libraries(
  tvox
  PRIVATE NoGraphicsAPI::NoGraphicsAPI
          NoGraphicsAPIUtility::utility
          SDL3::SDL3
          glm::glm
          cgltf
          meshoptimizer
          imgui
          tomlplusplus::tomlplusplus
          spdlog::spdlog)

target_include_directories(
  tvox
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}
          ${PROJECT_SOURCE_DIR}/third_party/vendored
          ${PROJECT_SOURCE_DIR}/resources/shaders/passes)

if(TVOX_DEVELOPMENT)
  target_sources(tvox PRIVATE graphics/debug/ShaderReload.cpp)
  target_compile_definitions(tvox PRIVATE TVOX_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
endif()

include(TvoxResources)
tvox_configure_resources(tvox)
