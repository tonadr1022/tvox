add_subdirectory(SDL)
add_subdirectory(glm)
add_subdirectory(meshoptimizer EXCLUDE_FROM_ALL)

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


# petafab includes the public shader compiler and Metal synchronization fixes.
# Backport only the shader change from sebbbi/NoGraphicsAPI#23 (5083bb1).
include(FetchContent)
find_program(PATCH_EXECUTABLE patch REQUIRED)
FetchContent_Declare(NoGraphicsAPI
  URL https://codeload.github.com/sebbbi/NoGraphicsAPI/tar.gz/ee7545df613e9337c67088e2d2c7f3dd6c4f198e
  URL_HASH SHA256=4960c95dc9533b5aa6bca6d470d6b69f5490c647643ac40b31555d03d26e1722
  PATCH_COMMAND "${PATCH_EXECUTABLE}" -p1 -i "${PROJECT_SOURCE_DIR}/cmake/nographicsapi-pr23.patch"
  EXCLUDE_FROM_ALL
)
FetchContent_MakeAvailable(NoGraphicsAPI)
file(SHA256 "${nographicsapi_SOURCE_DIR}/include/NoGraphicsAPI/shader.slang" shader_hash)
if(NOT shader_hash STREQUAL "2760ec5a01f39a347cd0c2b6ff86d7c1da04aa46fc9e389af461e247a1bdae77")
  message(FATAL_ERROR "Unexpected NoGraphicsAPI shader ABI. Check the petafab pin and PR 23 patch.")
endif()
