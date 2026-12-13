include(Shaders.cmake)
add_executable(
  tvox
  main.cpp
  App.cpp
  core/FileIo.cpp
  core/Logger.cpp
  platform/Window.cpp
  ImGuiConsoleUI.cpp
  graphics/Renderer.cpp
  graphics/RendererModel.cpp
  graphics/TextureHeap.cpp
  graphics/debug/ImGuiUI.cpp
  graphics/debug/ImGuiRenderer.cpp
  graphics/ModelLoad.cpp
  scene/Scene.cpp)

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
  PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${shader_dir}
          ${PROJECT_SOURCE_DIR}/third_party/vendored
          ${PROJECT_SOURCE_DIR}/resources/shaders/passes)

include(TvoxResources)
tvox_configure_resources(tvox)
