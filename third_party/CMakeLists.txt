add_subdirectory(SDL)
add_subdirectory(glm)
add_subdirectory(meshoptimizer EXCLUDE_FROM_ALL)
if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tomlplusplus/CMakeLists.txt")
  message(FATAL_ERROR "Initialize toml++ with git submodule update --init third_party/tomlplusplus")
endif()
add_subdirectory(tomlplusplus EXCLUDE_FROM_ALL)

add_library(imgui STATIC
  imgui/imgui.cpp
  imgui/imgui_draw.cpp
  imgui/imgui_tables.cpp
  imgui/imgui_widgets.cpp
  imgui/backends/imgui_impl_sdl3.cpp
)
target_include_directories(imgui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/imgui)
target_link_libraries(imgui PUBLIC SDL3::SDL3)

add_library(cgltf INTERFACE)
target_include_directories(cgltf INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/cgltf)

if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/NoGraphicsAPI/CMakeLists.txt")
  message(FATAL_ERROR "Initialize NoGraphicsAPI with git submodule update --init third_party/NoGraphicsAPI")
endif()
add_subdirectory(NoGraphicsAPI EXCLUDE_FROM_ALL)

# Apply sebbbi/NoGraphicsAPI#23 only to the build-tree shader include.
find_program(PATCH_EXECUTABLE patch REQUIRED)
set(shader_source "${CMAKE_CURRENT_SOURCE_DIR}/NoGraphicsAPI/include/NoGraphicsAPI/shader.slang")
set(shader_patch "${PROJECT_SOURCE_DIR}/cmake/nographicsapi-pr23.patch")
set(overlay "${CMAKE_CURRENT_BINARY_DIR}/shader_include")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${shader_source}" "${shader_patch}")
file(MAKE_DIRECTORY "${overlay}/NoGraphicsAPI")
execute_process(
  COMMAND "${PATCH_EXECUTABLE}" -f -o "${overlay}/patched.slang" "${shader_source}" -i "${shader_patch}"
  WORKING_DIRECTORY "${overlay}"
  COMMAND_ERROR_IS_FATAL ANY
)
file(COPY_FILE "${overlay}/patched.slang" "${overlay}/NoGraphicsAPI/shader.slang" ONLY_IF_DIFFERENT)
target_include_directories(NoGraphicsAPI BEFORE INTERFACE "$<BUILD_INTERFACE:${overlay}>")
