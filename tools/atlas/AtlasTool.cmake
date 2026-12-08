function(noon_add_atlas_tool_sources target)
    set(noon_dir "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../..")
    include("${noon_dir}/cmake/GLM.cmake")
    if(NOT NOON_ATLAS_JSON_INCLUDE_DIR)
        set(NOON_ATLAS_JSON_INCLUDE_DIR "${noon_dir}/../third_party/json")
    endif()
    target_sources("${target}" PRIVATE "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/main.cpp"
        "${noon_dir}/src/aseprite.cpp"
        "${noon_dir}/src/common.cpp"
        "${noon_dir}/src/image.cpp"
        "${noon_dir}/src/stream.cpp"
        "${noon_dir}/src/string.cpp")
    target_link_libraries("${target}" PRIVATE noon_glm)
    target_compile_features("${target}" PRIVATE cxx_std_17)
    if(MSVC)
        target_compile_options("${target}" PRIVATE /EHsc)
    endif()
    target_compile_definitions("${target}" PRIVATE NOON_OFFLINE_ASSETS)
    target_include_directories("${target}" PRIVATE "${noon_dir}/include"
        "${NOON_ATLAS_JSON_INCLUDE_DIR}" "${noon_dir}/src" "${CMAKE_CURRENT_FUNCTION_LIST_DIR}")
endfunction()
