include_guard(GLOBAL)
include(ExternalProject)

# All configurations share a native packer and a single staging directory.
function(blah_texture_atlases asset_root config stage)
    set(tool_source "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../tools/atlas")
    if(CMAKE_CROSSCOMPILING)
        set(host_output "${CMAKE_CURRENT_BINARY_DIR}/atlas-host/bin")
        set(host_executable "${host_output}/blah_atlas_packer")
        if(CMAKE_HOST_WIN32)
            string(APPEND host_executable ".exe")
        endif()
        set(BLAH_ATLAS_HOST_CXX_COMPILER "" CACHE FILEPATH "C++ compiler for the native atlas tool")
        set(host_compiler)
        set(host_make_program)
        if(CMAKE_MAKE_PROGRAM AND CMAKE_GENERATOR MATCHES "Ninja|Makefiles")
            list(APPEND host_make_program "-DCMAKE_MAKE_PROGRAM:FILEPATH=${CMAKE_MAKE_PROGRAM}")
        endif()
        if(BLAH_ATLAS_HOST_CXX_COMPILER)
            list(APPEND host_compiler "-DCMAKE_CXX_COMPILER:FILEPATH=${BLAH_ATLAS_HOST_CXX_COMPILER}")
        endif()
        FetchContent_GetProperties(glm SOURCE_DIR glm_host_source)
        ExternalProject_Add(blah_atlas_host
            SOURCE_DIR "${tool_source}"
            BINARY_DIR "${CMAKE_CURRENT_BINARY_DIR}/atlas-host/build"
            CONFIGURE_COMMAND "${CMAKE_COMMAND}" -E env --unset=CC --unset=CXX
                --unset=CMAKE_TOOLCHAIN_FILE "${CMAKE_COMMAND}" -S <SOURCE_DIR> -B <BINARY_DIR>
                -G "${CMAKE_GENERATOR}" "-DBLAH_ATLAS_HOST_OUTPUT=${host_output}"
                "-DBLAH_ATLAS_JSON_INCLUDE_DIR=${BLAH_ATLAS_JSON_INCLUDE_DIR}"
                "-DFETCHCONTENT_SOURCE_DIR_GLM=${glm_host_source}"
                -DCMAKE_BUILD_TYPE=Release ${host_make_program} ${host_compiler}
            BUILD_COMMAND "${CMAKE_COMMAND}" --build <BINARY_DIR> --config Release
            BUILD_BYPRODUCTS "${host_executable}"
            BUILD_ALWAYS TRUE
            INSTALL_COMMAND "")
        set(tool_command "${host_executable}")
        set(tool_dependencies blah_atlas_host "${host_executable}")
    else()
        add_subdirectory("${tool_source}" "${CMAKE_CURRENT_BINARY_DIR}/atlas-host")
        set(tool_command "$<TARGET_FILE:blah_atlas_packer>")
        set(tool_dependencies blah_atlas_packer)
    endif()

    file(GLOB_RECURSE asset_files LIST_DIRECTORIES false CONFIGURE_DEPENDS "${asset_root}/*")
    # The inventory changes on rename or deletion, even when remaining files are older.
    set(inventory "${CMAKE_CURRENT_BINARY_DIR}/atlas-inputs.txt")
    file(CONFIGURE OUTPUT "${inventory}" CONTENT "@asset_files@\n" @ONLY)
    set(stamp "${CMAKE_CURRENT_BINARY_DIR}/atlas-assets.stamp")
    set(driver "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/RunTextureAtlases.cmake")
    add_custom_command(OUTPUT "${stamp}" "${stage}/atlases/manifest.json"
        COMMAND "${CMAKE_COMMAND}" "-DTOOL=${tool_command}" "-DROOT=${asset_root}"
            "-DCONFIG=${config}" "-DSTAGE=${stage}"
            "-DCACHE=${CMAKE_CURRENT_BINARY_DIR}/atlas-cache.json" -P "${driver}"
        COMMAND "${CMAKE_COMMAND}" -E touch "${stamp}" "${stage}/atlases/manifest.json"
        DEPENDS ${tool_dependencies} "${driver}" "${config}" "${inventory}" ${asset_files}
        VERBATIM COMMENT "Generating and staging texture atlases")
    add_custom_target(blah_atlas_assets
        COMMAND "${CMAKE_COMMAND}" "-DSTAGE=${stage}"
            -P "${driver}"
        DEPENDS "${stamp}" "${stage}/atlases/manifest.json"
        VERBATIM COMMENT "Validating staged texture atlas pages")
    set(BLAH_ATLAS_STAMP "${stamp}" PARENT_SCOPE)
    set(BLAH_ATLAS_TOOL "${tool_command}" PARENT_SCOPE)
endfunction()
