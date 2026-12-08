include_guard(GLOBAL)

function(noon_configure_slang)
    # Slang runs on the build host, including when targeting WebAssembly.
    find_program(NOON_SLANGC NAMES slangc
        HINTS "$ENV{VULKAN_SDK}/bin" "$ENV{VULKAN_SDK}/Bin"
        NO_CMAKE_FIND_ROOT_PATH
        DOC "Path to the host Slang shader compiler")
    if(NOON_SLANGC)
        set(compiler "${NOON_SLANGC}")
    else()
        set(version 2026.23.1)
        string(TOLOWER "${CMAKE_HOST_SYSTEM_PROCESSOR}" arch)
        if(arch MATCHES "^(amd64|x86_64)$")
            set(arch x86_64)
        elseif(arch MATCHES "^(arm64|aarch64)$")
            set(arch aarch64)
        endif()
        set(Linux_x86_64 "linux-x86_64-glibc-2.27.tar.gz;eb0745c582337c4b3cfff79cde7890e0f37db5c98842a50f801e518d62a553ae")
        set(Linux_aarch64 "linux-aarch64-glibc-2.28.tar.gz;49fe1da81ff0b18050644c0cf353150ed5cdd7403c047a22b59f3f54b950a547")
        set(Darwin_x86_64 "macos-x86_64.zip;ec73be75a4614d205aa5bb560cbf3d6b3e7bb6fe4e53e068ffa08248192a2c5f")
        set(Darwin_aarch64 "macos-aarch64.zip;eceb103a4529412e15ac6ed4aa1c1134f925e3e185a41a6e9d420e1197096e9c")
        set(Windows_x86_64 "windows-x86_64.zip;88957ecbd51e0c45f6eab1c884138dc8a8f77a7f6b8963c9f01931a12e2eca43")
        set(Windows_aarch64 "windows-aarch64.zip;4107778886d39bea591dcb11cb74a2cb9ad85416fd76511489fa1c4d7b359c6a")
        set(package "${${CMAKE_HOST_SYSTEM_NAME}_${arch}}")
        if(NOT package)
            message(FATAL_ERROR "No Slang prebuilt for ${CMAKE_HOST_SYSTEM_NAME}/${arch}. Set NOON_SLANGC to a host compiler.")
        endif()
        list(GET package 0 archive)
        list(GET package 1 sha256)
        include(FetchContent)
        FetchContent_Declare(noon_slang
            URL "https://github.com/shader-slang/slang/releases/download/v${version}/slang-${version}-${archive}"
            URL_HASH "SHA256=${sha256}"
            SOURCE_SUBDIR prebuilt)
        FetchContent_MakeAvailable(noon_slang)
        find_program(compiler NAMES slangc PATHS "${noon_slang_SOURCE_DIR}/bin"
            NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH NO_CACHE REQUIRED)
    endif()
    message(STATUS "Noon shader compiler: ${compiler}")
    set_property(TARGET noon PROPERTY NOON_SLANG_COMPILER "${compiler}")
endfunction()

# Generate one header exposing a shader stage for each enabled renderer.
function(noon_compile_shader target name source entry stage)
    get_target_property(compiler noon NOON_SLANG_COMPILER)
    get_target_property(backends noon NOON_SHADER_BACKENDS)
    get_target_property(noon_source noon SOURCE_DIR)
    get_filename_component(source "${source}" ABSOLUTE)
    set(directory "${CMAKE_CURRENT_BINARY_DIR}/include")
    set(content "#pragma once\n#include <noon/compiled_shader.h>\n")
    set(cases "")
    foreach(backend IN LISTS backends)
        set(arguments "")
        set(id "${name}_${backend}")
        set(header "${directory}/${id}.hpp")
        set(depfile "${header}.d")
        if(backend STREQUAL "OpenGL")
            set(format glsl)
            set(style text)
            set(output "${directory}/${id}.glsl")
            set(version 330)
            if(EMSCRIPTEN)
                set(version "300 es")
            endif()
            set(embed_command COMMAND "${CMAKE_COMMAND}"
                "-DINPUT=${output}" "-DOUTPUT=${header}" "-DNAME=${id}"
                "-DSTAGE=${stage}" "-DVERSION=${version}"
                -P "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/EmbedGLSL.cmake")
            set(extra_outputs "${header}")
        else()
            set(output "${header}")
            set(extra_outputs "")
            set(embed_command "")
            set(style u8)
            if(backend STREQUAL "Vulkan")
                set(format spirv)
                # SDL's default Vulkan device requests API version 1.0.
                set(arguments -DNOON_SDL_GPU -profile spirv_1_0 -warnings-disable 50011)
            elseif(backend STREQUAL "Metal")
                set(format metal)
                set(arguments -DNOON_SDL_GPU)
                set(style text)
            else()
                # The DXBC target's internal HLSL emission packs constant buffers
                # into structs. Emit flat HLSL explicitly for uniform reflection.
                set(format hlsl)
                set(output "${directory}/${id}.hlsl")
                set(extra_outputs "${header}")
                set(profile sm_5_0)
                if(backend STREQUAL "D3D12")
                    set(profile sm_5_1)
                endif()
                set(arguments -profile "${profile}" -DNOON_DIRECT3D
                    -no-hlsl-pack-constant-buffer-elements)
                set(embed_command COMMAND "${compiler}" "${output}"
                    -entry "${entry}" -stage "${stage}" -target dxbc
                    -profile "${profile}" -pass-through fxc
                    -source-embed-style u8 -source-embed-name "${id}" -o "${header}")
            endif()
            if(output STREQUAL header)
                list(APPEND arguments -source-embed-style "${style}" -source-embed-name "${id}")
            endif()
        endif()
        add_custom_command(OUTPUT "${output}" ${extra_outputs}
            COMMAND "${compiler}" "${source}" -entry "${entry}" -stage "${stage}"
                -I "${noon_source}/shaders" -target "${format}" -matrix-layout-row-major -no-mangle
                -line-directive-mode none ${arguments} -depfile "${depfile}" -o "${output}"
            ${embed_command}
            DEPENDS "${source}" "${compiler}" "${CMAKE_CURRENT_FUNCTION_LIST_FILE}"
                "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/EmbedGLSL.cmake"
            DEPFILE "${depfile}"
            COMMENT "Compiling ${name} for ${backend} with Slang"
            VERBATIM)
        target_sources(${target} PRIVATE "${header}")
        string(APPEND content "#include \"${id}.hpp\"\n")
        if(style STREQUAL "text")
            string(APPEND cases "\t\tcase RendererType::${backend}: return {${id}};\n")
        else()
            string(APPEND cases "\t\tcase RendererType::${backend}: return {nullptr, ${id}, sizeof(${id})};\n")
        endif()
    endforeach()
    string(APPEND content "namespace Noon::CompiledShaders {\n"
        "static inline Stage ${name}(RendererType renderer) {\n\tswitch (renderer) {\n"
        "${cases}\t\tdefault: return {};\n\t}\n}\n}\n")
    file(CONFIGURE OUTPUT "${directory}/${name}.hpp" CONTENT "${content}" @ONLY)
    target_include_directories(${target} PRIVATE "${directory}")
endfunction()
