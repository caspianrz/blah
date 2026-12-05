function(blah_add_atlas_tool_sources target)
    set(blah_dir "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../..")
    include("${blah_dir}/cmake/GLM.cmake")
    if(NOT BLAH_ATLAS_JSON_INCLUDE_DIR)
        set(BLAH_ATLAS_JSON_INCLUDE_DIR "${blah_dir}/../third_party/json")
    endif()
    target_sources("${target}" PRIVATE "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/main.cpp"
        "${blah_dir}/src/blah_aseprite.cpp"
        "${blah_dir}/src/blah_common.cpp"
        "${blah_dir}/src/blah_image.cpp"
        "${blah_dir}/src/blah_stream.cpp"
        "${blah_dir}/src/blah_string.cpp")
    target_link_libraries("${target}" PRIVATE blah_glm)
    target_compile_features("${target}" PRIVATE cxx_std_17)
    if(MSVC)
        target_compile_options("${target}" PRIVATE /EHsc)
    endif()
    target_compile_definitions("${target}" PRIVATE BLAH_OFFLINE_ASSETS)
    target_include_directories("${target}" PRIVATE "${blah_dir}/include"
        "${BLAH_ATLAS_JSON_INCLUDE_DIR}" "${blah_dir}/src" "${CMAKE_CURRENT_FUNCTION_LIST_DIR}")
endfunction()
