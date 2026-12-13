function(tvox_configure_resources target)
  set(project_root "${PROJECT_SOURCE_DIR}/resources")
  set(project_files
    scene.toml
    fonts/ComicMono.ttf
    fonts/ComicMono-LICENSE.txt
    models/Cube/LICENSE.md
    models/Cube/glTF/Cube.gltf
    models/Cube/glTF/Cube.bin
    models/Cube/glTF/Cube_BaseColor.png
  )
  add_dependencies(${target} tvox_shaders)

  if(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
    include("${CMAKE_CURRENT_FUNCTION_LIST_DIR}/TvoxMacOS.cmake")
    tvox_configure_macos_bundle(${target} "${project_root}" "${project_files}" "${shader_outputs}")
    return()
  endif()

  set(output_dir "$<TARGET_FILE_DIR:${target}>")
  set(stage_commands)
  foreach(file IN LISTS project_files)
    cmake_path(GET file PARENT_PATH directory)
    list(APPEND stage_commands
      COMMAND ${CMAKE_COMMAND} -E make_directory "${output_dir}/project/${directory}"
      COMMAND ${CMAKE_COMMAND} -E copy_if_different "${project_root}/${file}"
        "${output_dir}/project/${file}")
  endforeach()
  add_custom_target(${target}_resources
    COMMAND ${CMAKE_COMMAND} -E make_directory "${output_dir}/shaders"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different ${shader_outputs} "${output_dir}/shaders"
    ${stage_commands}
    VERBATIM
  )
  add_dependencies(${target}_resources tvox_shaders)
  add_dependencies(${target} ${target}_resources)
endfunction()
