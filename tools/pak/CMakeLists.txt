cmake_minimum_required(VERSION 3.24)
project(blah-pak LANGUAGES CXX)

add_executable(blah-pak main.cpp)
set_target_properties(blah-pak PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES)
target_include_directories(blah-pak PRIVATE ../../src)

if(BLAH_PAK_OUTPUT_DIR)
	set_target_properties(blah-pak PROPERTIES RUNTIME_OUTPUT_DIRECTORY "$<1:${BLAH_PAK_OUTPUT_DIR}>")
endif()
if(MINGW)
	target_link_options(blah-pak PRIVATE -municode)
endif()

if(BLAH_ATLAS_JSON_INCLUDE_DIR)
	include(../atlas/AtlasTool.cmake)
	blah_add_atlas_tool_sources(blah-pak)
	target_compile_definitions(blah-pak PRIVATE BLAH_PAK_ATLASES)
endif()
