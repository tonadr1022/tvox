set(shader_dir "${CMAKE_CURRENT_BINARY_DIR}/shaders")
find_program(NOGRAPHICSAPI_SLANGC NAMES slangc REQUIRED)

function(tvox_shader pass entry stage)
  set(output "${shader_dir}/${pass}.${entry}.${NOGRAPHICSAPI_SHADER_EXTENSION}")
  NoGraphicsAPI_compile_slang("${output}"
    "${PROJECT_SOURCE_DIR}/resources/shaders/passes/${pass}.slang" "${entry}" "${stage}"
    DEPENDS "${NOGRAPHICSAPI_SLANGC}")
  set(shader_outputs ${shader_outputs} "${output}" PARENT_SCOPE)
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
