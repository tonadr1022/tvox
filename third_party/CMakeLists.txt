add_subdirectory(SDL)
add_subdirectory(metal-cpp)
add_subdirectory(glm)
add_subdirectory(OffsetAllocator)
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

set(JSON_BuildTests OFF CACHE BOOL "" FORCE)
set(JSON_Install OFF CACHE BOOL "" FORCE)
add_subdirectory(json)

# Slang: slim Metal cook path. Nested externals are initialized selectively —
# see third_party/init_slang_externals.sh (do not `git submodule update --recursive`).
set(SLANG_ENABLE_TESTS OFF CACHE BOOL "" FORCE)
set(SLANG_ENABLE_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SLANG_ENABLE_GFX OFF CACHE BOOL "" FORCE)
set(SLANG_ENABLE_SLANGD OFF CACHE BOOL "" FORCE)
set(SLANG_ENABLE_SLANGC OFF CACHE BOOL "" FORCE)
set(SLANG_ENABLE_SLANGI OFF CACHE BOOL "" FORCE)
set(SLANG_ENABLE_SLANGRT OFF CACHE BOOL "" FORCE)
set(SLANG_ENABLE_REPLAYER OFF CACHE BOOL "" FORCE)
set(SLANG_ENABLE_RECORD_REPLAY OFF CACHE BOOL "" FORCE)
set(SLANG_ENABLE_SLANG_RHI OFF CACHE BOOL "" FORCE)
set(SLANG_ENABLE_DXIL OFF CACHE BOOL "" FORCE)
set(SLANG_ENABLE_SLANG_GLSLANG OFF CACHE BOOL "" FORCE)
set(SLANG_ENABLE_SLANG_PROXY OFF CACHE BOOL "" FORCE)
set(SLANG_LIB_TYPE SHARED CACHE STRING "" FORCE)
add_subdirectory(slang)

# petafab includes the public shader compiler and Metal synchronization fixes.
# Backport only the shader change from sebbbi/NoGraphicsAPI#23 (5083bb1).
include(FetchContent)
find_package(Git REQUIRED)
FetchContent_Declare(NoGraphicsAPI
  URL https://codeload.github.com/sebbbi/NoGraphicsAPI/tar.gz/ee7545df613e9337c67088e2d2c7f3dd6c4f198e
  URL_HASH SHA256=4960c95dc9533b5aa6bca6d470d6b69f5490c647643ac40b31555d03d26e1722
  PATCH_COMMAND "${GIT_EXECUTABLE}" apply "${PROJECT_SOURCE_DIR}/cmake/nographicsapi-pr23.patch"
  EXCLUDE_FROM_ALL
)
FetchContent_MakeAvailable(NoGraphicsAPI)
