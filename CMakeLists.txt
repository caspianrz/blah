cmake_minimum_required(VERSION 4.0.0)
project(noon)
include(cmake/GLM.cmake)

# C++ version
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(noon
	src/app.cpp
	src/filesystem.cpp
	src/common.cpp
	src/time.cpp
	src/input.cpp
	src/stream.cpp
	src/graphics.cpp
	src/string.cpp
	src/batch.cpp
	src/scene2d.cpp
	src/scene2d_object.cpp
	src/scene2d_layers.cpp
	src/scene2d_input.cpp
	src/scene2d_layout.cpp
	src/scene_manager.cpp
	src/scene2d_transition.cpp
	src/scene2d_render.cpp
	src/scene2d_drawables.cpp
	src/scene2d_animation.cpp
	src/spritefont.cpp
	src/subtexture.cpp
	src/aseprite.cpp
	src/audio.cpp
	src/font.cpp
	src/image.cpp
	src/packer.cpp
	src/audio.cpp
	src/internal/renderer_opengl.cpp
	src/internal/renderer_d3d11.cpp
	src/internal/renderer_d3d12.cpp
	src/internal/renderer_vulkan.cpp
	src/internal/renderer_metal.cpp
	src/internal/platform.cpp
)

target_sources(noon PRIVATE src/hardware.cpp)
target_sources(noon
	PRIVATE
		src/resource_monitor.cpp
		src/vfs.cpp
		src/resource_manager.cpp
)
include(cmake/ResourcePackages.cmake)
if(NOT CMAKE_CROSSCOMPILING)
	add_subdirectory(tools/pak)
endif()
if(EMSCRIPTEN)
	target_sources(noon PRIVATE src/internal/resources/web.cpp)
else()
	find_package(Threads REQUIRED)
	target_link_libraries(noon PRIVATE Threads::Threads)
	if(WIN32)
		target_sources(noon PRIVATE src/internal/resources/windows.cpp)
		target_link_libraries(noon PRIVATE psapi pdh powrprof)
	elseif(APPLE)
		target_sources(noon PRIVATE src/internal/resources/macos.cpp)
	elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
		target_sources(noon PRIVATE src/internal/resources/linux.cpp)
	else()
		target_sources(noon PRIVATE src/internal/resources/generic.cpp)
	endif()
endif()

set(hardware_dir src/internal/hardware)
if(EMSCRIPTEN)
	target_sources(noon PRIVATE ${hardware_dir}/hardware_web.cpp)
elseif(WIN32)
	target_sources(noon PRIVATE ${hardware_dir}/hardware_windows.cpp)
	target_link_libraries(noon PRIVATE dxgi advapi32)
elseif(APPLE)
	enable_language(OBJCXX)
	target_sources(noon
		PRIVATE
			${hardware_dir}/hardware_macos.mm
			${hardware_dir}/hardware_posix.cpp
	)
	set_property(TARGET noon PROPERTY OBJCXX_STANDARD 17)
	target_link_libraries(noon PRIVATE "-framework Foundation" "-framework Metal")
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
	target_sources(noon
		PRIVATE
			${hardware_dir}/hardware_linux.cpp
			${hardware_dir}/hardware_posix.cpp
	)
else()
	target_sources(noon PRIVATE ${hardware_dir}/hardware_generic.cpp)
endif()

target_include_directories(noon
	PUBLIC
		$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
		$<BUILD_INTERFACE:${CMAKE_CURRENT_BINARY_DIR}/include>
		$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
	PRIVATE $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/src>
)

# Platform Variables
option(NOON_RENDERER_OPENGL "Make OpenGL Renderer available" ON)
option(NOON_RENDERER_VULKAN "Make Vulkan Renderer available" ON)
if(APPLE)
	option(NOON_RENDERER_METAL "Make Metal Renderer available" ON)
endif()
if(WIN32)
	option(NOON_RENDERER_D3D11 "Make D3D11 Renderer available" ON)
	option(NOON_RENDERER_D3D12 "Make D3D12 Renderer available" OFF)
endif()
option(NOON_NO_FUNCTIONAL "Don't use std::function" OFF)
option(NOON_NO_SHARED_PTR "Don't use std::shared_ptr for Resources" OFF)
option(NOON_NO_THREADING "Don't use threading" OFF)

# tracks which libraries we need to link, depends on Options above
set(LIBS "")

# use the OpenGL Renderer Backend
if(NOON_RENDERER_OPENGL)
	add_compile_definitions(NOON_RENDERER_OPENGL)
endif()

# use the D3D11 Renderer Backend
if(NOON_RENDERER_D3D11)
	add_compile_definitions(NOON_RENDERER_D3D11)
	set(LIBS ${LIBS} d3d11.lib dxguid.lib)
endif()

# use the D3D12 Renderer Backend
if(NOON_RENDERER_D3D12)
	if(NOT WIN32)
		message(FATAL_ERROR "The D3D12 renderer requires Windows")
	endif()
	add_compile_definitions(NOON_RENDERER_D3D12)
	set(LIBS ${LIBS} d3d12.lib dxgi.lib)
endif()

if(NOON_RENDERER_D3D11 OR NOON_RENDERER_D3D12)
	set(LIBS ${LIBS} D3Dcompiler.lib)
endif()

if(NOON_RENDERER_METAL)
	if(NOT APPLE OR EMSCRIPTEN)
		message(FATAL_ERROR "The Metal renderer requires a native Apple platform")
	endif()
	target_compile_definitions(noon PRIVATE NOON_RENDERER_METAL)
endif()

if(NOON_RENDERER_VULKAN)
	if(EMSCRIPTEN)
		message(FATAL_ERROR "The Vulkan renderer requires native SDL3")
	endif()

	include(FetchContent)
	FetchContent_Declare(
		spirv_reflect
		GIT_REPOSITORY
		https://github.com/KhronosGroup/SPIRV-Reflect.git
		GIT_TAG
		c637858562fbce1b6f5dc7ca48d4e8a5bd117b70
	)
	set(SPIRV_REFLECT_EXECUTABLE OFF)
	set(SPIRV_REFLECT_STATIC_LIB ON)
	FetchContent_MakeAvailable(spirv_reflect)
	add_compile_definitions(NOON_RENDERER_VULKAN)
	set(LIBS ${LIBS} spirv-reflect-static)
endif()

# Emscripten provides SDL3 as a port. Usage requirements must reach the
# executable too, since noon itself is only a static library.
if(EMSCRIPTEN)

	if(NOT NOON_RENDERER_OPENGL OR NOON_RENDERER_D3D11)
		message(FATAL_ERROR
			"Emscripten requires the OpenGL renderer and no D3D11 renderer"
		)
	endif()
	target_compile_options(noon PUBLIC "-sUSE_SDL=3")
	target_link_options(noon
		PUBLIC
			"-sUSE_SDL=3"
			"-sMIN_WEBGL_VERSION=2"
			"-sMAX_WEBGL_VERSION=2"
			"-sGL_ENABLE_GET_PROC_ADDRESS=1"
			"-sALLOW_MEMORY_GROWTH=1"
	)
	target_compile_definitions(noon PUBLIC NOON_NO_THREADING)

	# Pull SDL3 from its Github repo
else()
	if(NOT DEFINED NOON_SDL3_LIBS)
		include(FetchContent)
		set(FETCHCONTENT_QUIET FALSE)

		FetchContent_Declare(
			SDL3
			GIT_REPOSITORY
			https://github.com/libsdl-org/SDL
			GIT_TAG
			release-3.4.18
			GIT_PROGRESS
			TRUE
		)
		set(SDL_STATIC ON CACHE BOOL "" FORCE)
		FetchContent_MakeAvailable(SDL3)
		set(NOON_SDL3_LIBS SDL3::SDL3-static)
		set(NOON_SDL3_INCLUDE ${sdl3_SOURCE_DIRS}/include)
	endif()

	# statically link SDL3 since we're building it ourselves
	set(LIBS ${LIBS} ${NOON_SDL3_LIBS})
	target_include_directories(noon PRIVATE ${NOON_SDL3_INCLUDE})
endif()

target_link_libraries(noon PUBLIC noon_glm PRIVATE ${LIBS})

# toggle options
if(NOON_NO_FUNCTIONAL)
	add_compile_definitions(NOON_NO_FUNCTIONAL)
endif()
if(NOON_NO_SHARED_PTR)
	add_compile_definitions(NOON_NO_SHARED_PTR)
endif()
if(NOON_NO_THREADING)
	add_compile_definitions(NOON_NO_THREADING)
endif()

# Only compile shader variants for the backends included in this build.
set(shader_backends "")
foreach(backend IN ITEMS OpenGL Vulkan Metal D3D11 D3D12)
	string(TOUPPER "${backend}" option_suffix)
	if(NOON_RENDERER_${option_suffix})
		list(APPEND shader_backends "${backend}")
	endif()
endforeach()
if(shader_backends)
	set_property(TARGET noon PROPERTY NOON_SHADER_BACKENDS "${shader_backends}")
	target_sources(noon PRIVATE src/internal/batch_shader.cpp src/post_process.cpp)
	target_compile_definitions(noon PRIVATE NOON_HAS_POST_PROCESS)
	include(cmake/Slang.cmake)
	noon_configure_slang()
	noon_compile_shader(
		noon
		batch_vertex
		shaders/batch_vertex.slang
		vs_main
		vertex
	)
	noon_compile_shader(
		noon
		batch_fragment
		shaders/batch_fragment.slang
		ps_main
		fragment
	)
	noon_compile_shader(
		noon
		post_grayscale
		shaders/post_grayscale.slang
		ps_main
		fragment
	)
endif()

# Applications can opt into atlas loading with their vendored JSON headers.
if(NOON_ATLAS_JSON_INCLUDE_DIR)
	target_sources(noon PRIVATE src/sprite_asset.cpp)
	target_include_directories(noon PRIVATE "${NOON_ATLAS_JSON_INCLUDE_DIR}")
	target_compile_definitions(noon PUBLIC NOON_TEXTURE_ATLASES)
endif()

if(EMSCRIPTEN)
	target_compile_options(noon PUBLIC -fexceptions)
	target_link_options(noon PUBLIC -fexceptions)
endif()
