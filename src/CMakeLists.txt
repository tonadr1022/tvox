include(Shaders.cmake)
add_executable(tvox
  main.cpp
  App.cpp
  core/FileIo.cpp
  platform/Window.cpp
  graphics/Renderer.cpp
  graphics/Scene.cpp
  graphics/Textures.cpp
  graphics/debug/DebugUI.cpp
  graphics/debug/ImGuiRenderer.cpp
  graphics/ModelLoad.cpp
)
add_dependencies(tvox tvox_shaders)
target_compile_definitions(tvox PRIVATE
  TVOX_SHADER_DIR="${shader_dir}"
  TVOX_CUBE_PATH="${PROJECT_SOURCE_DIR}/resources/models/Cube/glTF/Cube.gltf"
)
target_link_libraries(tvox PRIVATE
  NoGraphicsAPI::NoGraphicsAPI NoGraphicsAPIUtility::utility
  SDL3::SDL3 glm::glm cgltf meshoptimizer imgui
)
target_include_directories(tvox PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}
  ${PROJECT_SOURCE_DIR}/third_party/vendored
  ${PROJECT_SOURCE_DIR}/resources/shaders/passes
)
