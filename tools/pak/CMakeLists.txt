cmake_minimum_required(VERSION 3.24)
project(noon-pak LANGUAGES CXX)

add_executable(noon-pak main.cpp)
set_target_properties(noon-pak PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED YES)
target_include_directories(noon-pak PRIVATE ../../src)

if(NOON_PAK_OUTPUT_DIR)
	set_target_properties(noon-pak PROPERTIES RUNTIME_OUTPUT_DIRECTORY "$<1:${NOON_PAK_OUTPUT_DIR}>")
endif()
if(MINGW)
	target_link_options(noon-pak PRIVATE -municode)
endif()

if(NOON_ATLAS_JSON_INCLUDE_DIR)
	include(../atlas/AtlasTool.cmake)
	noon_add_atlas_tool_sources(noon-pak)
	target_compile_definitions(noon-pak PRIVATE NOON_PAK_ATLASES)
endif()
