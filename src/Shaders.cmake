set(shader_dir "${CMAKE_CURRENT_BINARY_DIR}/compiled_shaders")
find_program(NOGRAPHICSAPI_SLANGC NAMES slangc REQUIRED)

# Generate the runtime lookup from the same declarations as the build rules.
set(shader_manifest
    "#pragma once
namespace gfx::shaders {
struct Artifact { const char* path; const char* entry; };
")
function(tvox_shader pass entry stage)
  set(filename "${pass}.${entry}.${NOGRAPHICSAPI_SHADER_EXTENSION}")
  set(output "${shader_dir}/${filename}")
  nographicsapi_compile_slang(
    "${output}" "${PROJECT_SOURCE_DIR}/resources/shaders/passes/${pass}.slang"
    "${entry}" "${stage}" DEPENDS "${NOGRAPHICSAPI_SLANGC}")
  string(
    APPEND
    shader_manifest
    "inline constexpr Artifact ${pass}_${stage}{\"shaders/${filename}\", \"${entry}\"};\n"
  )
  set(shader_manifest
      "${shader_manifest}"
      PARENT_SCOPE)
  set(shader_outputs
      ${shader_outputs} "${output}"
      PARENT_SCOPE)
endfunction()

foreach(pass basic_tri post_process imgui)
  tvox_shader(${pass} vs_main vertex)
  tvox_shader(${pass} fs_main fragment)
endforeach()
tvox_shader(meshlet task_main amplification)
tvox_shader(meshlet mesh_main mesh)
tvox_shader(meshlet fs_main fragment)
tvox_shader(basic comp_main compute)
add_custom_target(tvox_shaders DEPENDS ${shader_outputs})
file(
  GENERATE
  OUTPUT "${shader_dir}/Artifacts.hpp"
  CONTENT "${shader_manifest}}\n")
