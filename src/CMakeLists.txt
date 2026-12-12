include(Shaders.cmake)
add_executable(tvox
  main.cpp
  App.cpp
  core/FileIo.cpp
  platform/Window.cpp
  graphics/Renderer.cpp
  graphics/RendererModel.cpp
  graphics/TextureHeap.cpp
  graphics/debug/ImGuiUI.cpp
  graphics/debug/ImGuiRenderer.cpp
  graphics/debug/MetalHud.mm
  graphics/ModelLoad.cpp
)
add_dependencies(tvox tvox_shaders)
target_compile_definitions(tvox PRIVATE
  TVOX_CUBE_PATH="${PROJECT_SOURCE_DIR}/resources/models/Cube/glTF/Cube.gltf"
)
target_link_libraries(tvox PRIVATE
  NoGraphicsAPI::NoGraphicsAPI NoGraphicsAPIUtility::utility
  SDL3::SDL3 glm::glm cgltf meshoptimizer imgui
)
target_include_directories(tvox PRIVATE
  ${CMAKE_CURRENT_SOURCE_DIR}
  ${shader_dir}
  ${PROJECT_SOURCE_DIR}/third_party/vendored
  ${PROJECT_SOURCE_DIR}/resources/shaders/passes
)

# Static SDL uses Objective-C class message stubs that mold 3.0 cannot link.
get_target_property(sdl_type SDL3::SDL3 TYPE)
if(APPLE AND sdl_type STREQUAL "SHARED_LIBRARY" AND CMAKE_GENERATOR MATCHES "Ninja|Makefiles")
  find_program(TVOX_MOLD_MACHO NAMES ld64.mold mold-macho HINTS "${PROJECT_SOURCE_DIR}/build/tools")
  if(TVOX_MOLD_MACHO AND EXISTS "${TVOX_MOLD_MACHO}")
    target_link_options(tvox PRIVATE "-fuse-ld=${TVOX_MOLD_MACHO}")
  endif()
endif()
