function(tvox_configure_macos_bundle target project_root project_files)
  set_target_properties(${target} PROPERTIES
    MACOSX_BUNDLE TRUE
    MACOSX_BUNDLE_INFO_PLIST "${PROJECT_SOURCE_DIR}/src/platform/Info.plist.in"
    MACOSX_BUNDLE_GUI_IDENTIFIER "io.github.tonadr1022.tvox"
    MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
    MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
  )

  foreach(file IN LISTS project_files)
    cmake_path(GET file PARENT_PATH directory)
    set(asset "${project_root}/${file}")
    set_source_files_properties("${asset}" PROPERTIES
      MACOSX_PACKAGE_LOCATION "Resources/project/${directory}")
    target_sources(${target} PRIVATE "${asset}")
  endforeach()

  # The cooker tracks transitive dependencies and runs even without native build work.
  add_custom_target(${target}_shaders
    COMMAND "${PROJECT_SOURCE_DIR}/scripts/compile-shaders.sh"
      --stage-resources "$<TARGET_BUNDLE_CONTENT_DIR:${target}>/Resources"
    VERBATIM)
  add_dependencies(${target} ${target}_shaders)

  get_target_property(sdl_type SDL3::SDL3 TYPE)
  if(sdl_type STREQUAL "SHARED_LIBRARY")
    set_target_properties(${target} PROPERTIES
      BUILD_WITH_INSTALL_RPATH TRUE
      INSTALL_RPATH "@executable_path/../Frameworks"
    )
    set(frameworks "$<TARGET_BUNDLE_CONTENT_DIR:${target}>/Frameworks")
    add_custom_command(TARGET ${target} POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E make_directory "${frameworks}"
      COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:SDL3::SDL3>"
        "${frameworks}/$<TARGET_SONAME_FILE_NAME:SDL3::SDL3>"
      VERBATIM
    )

    # Static SDL uses Objective-C class message stubs that mold 3.0 cannot link.
    if(CMAKE_GENERATOR MATCHES "Ninja|Makefiles")
      find_program(TVOX_MOLD_MACHO NAMES ld64.mold mold-macho HINTS "${PROJECT_SOURCE_DIR}/build/tools")
      if(TVOX_MOLD_MACHO AND EXISTS "${TVOX_MOLD_MACHO}")
        target_link_options(${target} PRIVATE "-fuse-ld=${TVOX_MOLD_MACHO}")
      endif()
    endif()
  endif()
endfunction()
