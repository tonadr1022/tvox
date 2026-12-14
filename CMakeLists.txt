cmake_minimum_required(VERSION 4.1)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

project(tvox VERSION 0.1 LANGUAGES C CXX)
if(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
  enable_language(OBJC OBJCXX)
endif()

set(CMAKE_MODULE_PATH "${CMAKE_MODULE_PATH};${CMAKE_SOURCE_DIR}/cmake")
include(Warnings)
add_project_warnings(project_warnings)

add_subdirectory(third_party)
add_subdirectory(src)

add_custom_target(tvox_shaders
  COMMAND "${PROJECT_SOURCE_DIR}/scripts/compile-shaders.sh"
  USES_TERMINAL
  VERBATIM
)

# clangd and the command-line tools share the last configured compilation database.
if(CMAKE_GENERATOR MATCHES "Ninja|Makefiles" AND CMAKE_EXPORT_COMPILE_COMMANDS)
  file(MAKE_DIRECTORY "${PROJECT_SOURCE_DIR}/build")
  file(CREATE_LINK "${CMAKE_BINARY_DIR}" "${PROJECT_SOURCE_DIR}/build/active" SYMBOLIC)
endif()
