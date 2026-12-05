cmake_minimum_required(VERSION 4.0)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(BlahAtlasHost LANGUAGES CXX)
endif()
set(blah_dir "${CMAKE_CURRENT_SOURCE_DIR}/../..")
include("${blah_dir}/cmake/GLM.cmake")
if(NOT BLAH_ATLAS_JSON_INCLUDE_DIR)
    set(BLAH_ATLAS_JSON_INCLUDE_DIR "${blah_dir}/../third_party/json")
endif()
add_executable(blah_atlas_packer main.cpp
    "${blah_dir}/src/blah_aseprite.cpp"
    "${blah_dir}/src/blah_common.cpp"
    "${blah_dir}/src/blah_image.cpp"
    "${blah_dir}/src/blah_stream.cpp"
    "${blah_dir}/src/blah_string.cpp")
target_link_libraries(blah_atlas_packer PRIVATE blah_glm)
target_compile_features(blah_atlas_packer PRIVATE cxx_std_17)
if(MSVC)
    target_compile_options(blah_atlas_packer PRIVATE /EHsc)
endif()
target_compile_definitions(blah_atlas_packer PRIVATE BLAH_OFFLINE_ASSETS)
target_include_directories(blah_atlas_packer PRIVATE "${blah_dir}/include"
    "${BLAH_ATLAS_JSON_INCLUDE_DIR}")
if(DEFINED BLAH_ATLAS_HOST_OUTPUT)
    set_target_properties(blah_atlas_packer PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${BLAH_ATLAS_HOST_OUTPUT}/$<0:>")
endif()
