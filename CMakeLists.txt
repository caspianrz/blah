cmake_minimum_required(VERSION 4.0.0)
project(blah)
include(cmake/GLM.cmake)

# C++ version
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(blah
	src/blah_app.cpp
	src/blah_filesystem.cpp
	src/blah_common.cpp
	src/blah_time.cpp
	src/blah_input.cpp
	src/blah_stream.cpp
	src/blah_graphics.cpp
	src/blah_string.cpp
	src/blah_batch.cpp
	src/blah_scene2d.cpp
	src/blah_scene2d_object.cpp
	src/blah_scene2d_layers.cpp
	src/blah_scene2d_input.cpp
	src/blah_scene2d_layout.cpp
	src/blah_scene_manager.cpp
	src/blah_scene2d_transition.cpp
	src/blah_scene2d_render.cpp
	src/blah_scene2d_drawables.cpp
	src/blah_scene2d_animation.cpp
	src/blah_spritefont.cpp
	src/blah_subtexture.cpp
	src/blah_aseprite.cpp
	src/blah_audio.cpp
	src/blah_font.cpp
	src/blah_image.cpp
	src/blah_packer.cpp
	src/blah_audio.cpp
	src/internal/blah_renderer_opengl.cpp
	src/internal/blah_renderer_d3d11.cpp
	src/internal/blah_renderer_d3d12.cpp
	src/internal/blah_renderer_vulkan.cpp
	src/internal/blah_renderer_metal.cpp
	src/internal/blah_platform.cpp
)

target_sources(blah PRIVATE src/blah_hardware.cpp)
target_sources(blah PRIVATE src/blah_resource_monitor.cpp src/blah_vfs.cpp src/blah_resource_manager.cpp)
include(cmake/ResourcePackages.cmake)
if(NOT CMAKE_CROSSCOMPILING)
	add_subdirectory(tools/pak)
endif()
if(EMSCRIPTEN)
	target_sources(blah PRIVATE src/internal/resources/web.cpp)
else()
	find_package(Threads REQUIRED)
	target_link_libraries(blah PRIVATE Threads::Threads)
	if(WIN32)
		target_sources(blah PRIVATE src/internal/resources/windows.cpp)
		target_link_libraries(blah PRIVATE psapi pdh powrprof)
	elseif(APPLE)
		target_sources(blah PRIVATE src/internal/resources/macos.cpp)
	elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
		target_sources(blah PRIVATE src/internal/resources/linux.cpp)
	else()
		target_sources(blah PRIVATE src/internal/resources/generic.cpp)
	endif()
endif()

set(hardware_dir src/internal/hardware)
if(EMSCRIPTEN)
	target_sources(blah PRIVATE ${hardware_dir}/blah_hardware_web.cpp)
elseif(WIN32)
	target_sources(blah PRIVATE ${hardware_dir}/blah_hardware_windows.cpp)
	target_link_libraries(blah PRIVATE dxgi advapi32)
elseif(APPLE)
	enable_language(OBJCXX)
	target_sources(blah PRIVATE ${hardware_dir}/blah_hardware_macos.mm ${hardware_dir}/blah_hardware_posix.cpp)
	set_property(TARGET blah PROPERTY OBJCXX_STANDARD 17)
	target_link_libraries(blah PRIVATE "-framework Foundation" "-framework Metal")
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
	target_sources(blah PRIVATE ${hardware_dir}/blah_hardware_linux.cpp ${hardware_dir}/blah_hardware_posix.cpp)
else()
	target_sources(blah PRIVATE ${hardware_dir}/blah_hardware_generic.cpp)
endif()

target_include_directories(blah
	PUBLIC
	$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
	$<BUILD_INTERFACE:${CMAKE_CURRENT_BINARY_DIR}/include>
	$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
	PRIVATE
	$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/src>
)

# Platform Variables
option(BLAH_RENDERER_OPENGL "Make OpenGL Renderer available" ON)
option(BLAH_RENDERER_VULKAN "Make Vulkan Renderer available" ON)
if (APPLE)
	option(BLAH_RENDERER_METAL "Make Metal Renderer available" ON)
endif()
if (WIN32)
	option(BLAH_RENDERER_D3D11 "Make D3D11 Renderer available" ON)
	option(BLAH_RENDERER_D3D12 "Make D3D12 Renderer available" OFF)
endif()
option(BLAH_NO_FUNCTIONAL "Don't use std::function" OFF)
option(BLAH_NO_SHARED_PTR "Don't use std::shared_ptr for Resources" OFF)
option(BLAH_NO_THREADING "Don't use threading" OFF)

# tracks which libraries we need to link, depends on Options above
set(LIBS "")

# use the OpenGL Renderer Backend
if (BLAH_RENDERER_OPENGL)
	add_compile_definitions(BLAH_RENDERER_OPENGL)
endif()

# use the D3D11 Renderer Backend
if (BLAH_RENDERER_D3D11)
	add_compile_definitions(BLAH_RENDERER_D3D11)
	set(LIBS ${LIBS} d3d11.lib dxguid.lib)
endif()

# use the D3D12 Renderer Backend
if (BLAH_RENDERER_D3D12)
	if (NOT WIN32)
		message(FATAL_ERROR "The D3D12 renderer requires Windows")
	endif()
	add_compile_definitions(BLAH_RENDERER_D3D12)
	set(LIBS ${LIBS} d3d12.lib dxgi.lib)
endif()

if (BLAH_RENDERER_D3D11 OR BLAH_RENDERER_D3D12)
	set(LIBS ${LIBS} D3Dcompiler.lib)
endif()

if (BLAH_RENDERER_METAL)
	if (NOT APPLE OR EMSCRIPTEN)
		message(FATAL_ERROR "The Metal renderer requires a native Apple platform")
	endif()
	target_compile_definitions(blah PRIVATE BLAH_RENDERER_METAL)
endif()

if (BLAH_RENDERER_VULKAN)
	if (EMSCRIPTEN)
		message(FATAL_ERROR "The Vulkan renderer requires native SDL3")
	endif()

	include(FetchContent)
	FetchContent_Declare(spirv_reflect
		GIT_REPOSITORY https://github.com/KhronosGroup/SPIRV-Reflect.git
		GIT_TAG c637858562fbce1b6f5dc7ca48d4e8a5bd117b70
	)
	set(SPIRV_REFLECT_EXECUTABLE OFF)
	set(SPIRV_REFLECT_STATIC_LIB ON)
	FetchContent_MakeAvailable(spirv_reflect)
	add_compile_definitions(BLAH_RENDERER_VULKAN)
	set(LIBS ${LIBS} spirv-reflect-static)
endif()

# Emscripten provides SDL3 as a port. Usage requirements must reach the
# executable too, since blah itself is only a static library.
if (EMSCRIPTEN)
	
	if (NOT BLAH_RENDERER_OPENGL OR BLAH_RENDERER_D3D11)
		message(FATAL_ERROR "Emscripten requires the OpenGL renderer and no D3D11 renderer")
	endif()
	target_compile_options(blah PUBLIC "-sUSE_SDL=3")
	target_link_options(blah PUBLIC
		"-sUSE_SDL=3"
		"-sMIN_WEBGL_VERSION=2"
		"-sMAX_WEBGL_VERSION=2"
		"-sGL_ENABLE_GET_PROC_ADDRESS=1"
		"-sALLOW_MEMORY_GROWTH=1"
	)
	target_compile_definitions(blah PUBLIC BLAH_NO_THREADING)

# Pull SDL3 from its Github repo
else()
	if (NOT DEFINED BLAH_SDL3_LIBS)
		include(FetchContent)
		set(FETCHCONTENT_QUIET FALSE)

		FetchContent_Declare(
			SDL3
			GIT_REPOSITORY https://github.com/libsdl-org/SDL
			GIT_TAG release-3.4.18
			GIT_PROGRESS TRUE
		)
		set(SDL_STATIC ON CACHE BOOL "" FORCE)
		FetchContent_MakeAvailable(SDL3)
		set(BLAH_SDL3_LIBS SDL3::SDL3-static)
		set(BLAH_SDL3_INCLUDE ${sdl3_SOURCE_DIRS}/include)
	endif()

	# statically link SDL3 since we're building it ourselves
	set(LIBS ${LIBS} ${BLAH_SDL3_LIBS})
	target_include_directories(blah PRIVATE ${BLAH_SDL3_INCLUDE})
endif()

target_link_libraries(blah PUBLIC blah_glm PRIVATE ${LIBS})

# toggle options
if (BLAH_NO_FUNCTIONAL)
	add_compile_definitions(BLAH_NO_FUNCTIONAL)
endif()
if (BLAH_NO_SHARED_PTR)
	add_compile_definitions(BLAH_NO_SHARED_PTR)
endif()
if (BLAH_NO_THREADING)
	add_compile_definitions(BLAH_NO_THREADING)
endif()


# Only compile shader variants for the backends included in this build.
set(shader_backends "")
foreach(backend IN ITEMS OpenGL Vulkan Metal D3D11 D3D12)
	string(TOUPPER "${backend}" option_suffix)
	if(BLAH_RENDERER_${option_suffix})
		list(APPEND shader_backends "${backend}")
	endif()
endforeach()
if(shader_backends)
	set_property(TARGET blah PROPERTY BLAH_SHADER_BACKENDS "${shader_backends}")
	target_sources(blah PRIVATE src/internal/blah_batch_shader.cpp src/blah_post_process.cpp)
	target_compile_definitions(blah PRIVATE BLAH_HAS_POST_PROCESS)
	include(cmake/Slang.cmake)
	blah_configure_slang()
	blah_compile_shader(blah batch_vertex shaders/batch_vertex.slang vs_main vertex)
	blah_compile_shader(blah batch_fragment shaders/batch_fragment.slang ps_main fragment)
	blah_compile_shader(blah post_grayscale shaders/post_grayscale.slang ps_main fragment)
endif()

# Applications can opt into atlas loading with their vendored JSON headers.
if(BLAH_ATLAS_JSON_INCLUDE_DIR)
	target_sources(blah PRIVATE src/blah_sprite_asset.cpp)
	target_include_directories(blah PRIVATE "${BLAH_ATLAS_JSON_INCLUDE_DIR}")
	target_compile_definitions(blah PUBLIC BLAH_TEXTURE_ATLASES)
endif()

if(EMSCRIPTEN)
	target_compile_options(blah PUBLIC -fexceptions)
	target_link_options(blah PUBLIC -fexceptions)
endif()

option(BLAH_SCENE2D_TESTS "Build Scene2D regression tests and benchmarks" OFF)
if(BLAH_SCENE2D_TESTS)
	enable_testing()
	add_executable(blah_scene2d_tests tests/scene2d/scene2d_tests.cpp)
	target_link_libraries(blah_scene2d_tests PRIVATE blah)
	add_test(NAME blah_scene2d_cpu COMMAND blah_scene2d_tests)
	add_executable(blah_scene2d_benchmark tests/scene2d/scene2d_benchmark.cpp)
	target_link_libraries(blah_scene2d_benchmark PRIVATE blah)
endif()

option(BLAH_SCENE2D_EXAMPLES "Build the Scene2D demo" OFF)
if(shader_backends AND (BLAH_SCENE2D_TESTS OR BLAH_SCENE2D_EXAMPLES))
	blah_compile_shader(blah scene2d_example_transition examples/scene2d/transition.slang ps_main fragment)
	if(BLAH_SCENE2D_TESTS)
		target_compile_definitions(blah_scene2d_tests PRIVATE BLAH_SCENE2D_TEST_SHADER)
	endif()
	if(BLAH_SCENE2D_EXAMPLES)
		add_executable(blah_scene2d_example examples/scene2d/main.cpp)
		target_link_libraries(blah_scene2d_example PRIVATE blah)
	endif()
endif()

option(BLAH_RESOURCE_TESTS "Build virtual asset and packaging regression tests" OFF)
option(BLAH_RESOURCE_GPU_TESTS "Run GPU-backed atlas tests with an available renderer" OFF)
if(BLAH_RESOURCE_TESTS AND NOT CMAKE_CROSSCOMPILING)
	enable_testing()
	add_executable(blah_vfs_tests tests/resources/vfs.cpp)
	target_link_libraries(blah_vfs_tests PRIVATE blah)
	add_executable(blah_pak_test_fixtures tests/resources/fixtures.cpp)
	target_include_directories(blah_pak_test_fixtures PRIVATE src)
	if(BLAH_ATLAS_JSON_INCLUDE_DIR)
		add_executable(blah_atlas_tests tests/resources/atlases.cpp)
		target_link_libraries(blah_atlas_tests PRIVATE blah)
		set(atlas_tests "-DATLAS=$<TARGET_FILE:blah_atlas_tests>")
	endif()
	add_test(NAME blah_resource_packages COMMAND "${CMAKE_COMMAND}"
		"-DPAK=$<TARGET_FILE:blah-pak>"
		"-DVFS=$<TARGET_FILE:blah_vfs_tests>"
		"-DFIXTURES=$<TARGET_FILE:blah_pak_test_fixtures>"
		${atlas_tests}
		"-DWORK=${CMAKE_CURRENT_BINARY_DIR}/resource-package-test-$<CONFIG>"
		"-DMODULE=${CMAKE_CURRENT_SOURCE_DIR}/cmake/ResourcePackages.cmake"
		"-DGENERATOR=${CMAKE_GENERATOR}"
		-P "${CMAKE_CURRENT_SOURCE_DIR}/tests/resources/packages.cmake")
	if(BLAH_RESOURCE_GPU_TESTS AND TARGET blah_atlas_tests)
		set_tests_properties(blah_resource_packages PROPERTIES FIXTURES_SETUP blah_atlas_fixture)
		add_test(NAME blah_atlas_gpu COMMAND blah_atlas_tests gpu
			"${CMAKE_CURRENT_BINARY_DIR}/resource-package-test-$<CONFIG>/atlas.pak")
		set_tests_properties(blah_atlas_gpu PROPERTIES FIXTURES_REQUIRED blah_atlas_fixture)
	endif()
endif()
