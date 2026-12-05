function(run)
	execute_process(COMMAND ${ARGV} RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error)
	if(NOT status STREQUAL "0")
		message(FATAL_ERROR "${ARGV}\n${output}\n${error}")
	endif()
endfunction()

function(reject)
	execute_process(COMMAND ${ARGV} RESULT_VARIABLE status OUTPUT_QUIET ERROR_QUIET)
	if(status STREQUAL "0")
		message(FATAL_ERROR "Unexpected success: ${ARGV}")
	endif()
endfunction()

file(REMOVE_RECURSE "${WORK}")
file(MAKE_DIRECTORY "${WORK}/assets/ui/icons")
file(REAL_PATH "${WORK}" WORK)
set(source "${WORK}/assets")
set(archive "${WORK}/assets.pak")
file(WRITE "${source}/ui/icons/settings.txt" "original")
file(WRITE "${source}/ignore.tmp" "ignored")
run("${PAK}" pack "${source}" --exclude "**/*.tmp" -o "${archive}" --mount assets)
run("${PAK}" verify "${archive}")
run("${PAK}" extract "${archive}" -o "${WORK}/extracted")
run("${CMAKE_COMMAND}" -E compare_files "${source}/ui/icons/settings.txt" "${WORK}/extracted/ui/icons/settings.txt")
file(WRITE "${WORK}/resources.toml" [=[
[[package]]
name = "assets"
mount = "@assets"
output = "configured.pak"
directories = [
  "assets", # nested source
]
include = ["**/*"]
exclude = ["**/*.tmp"]
compression = "none"
]=])
run("${PAK}" pack --config "${WORK}/resources.toml")
run("${CMAKE_COMMAND}" -E compare_files "${archive}" "${WORK}/configured.pak")

run("${FIXTURES}" "${archive}" "${WORK}/corrupt.pak" "${WORK}/traversal.pak" "${WORK}/invalid-index.pak")
reject("${PAK}" verify "${WORK}/corrupt.pak")
reject("${PAK}" extract "${WORK}/traversal.pak" -o "${WORK}/unsafe")
reject("${PAK}" list "${WORK}/invalid-index.pak")
if(EXISTS "${WORK}/unsafe")
	message(FATAL_ERROR "Malformed archive left an extraction tree")
endif()
if(UNIX)
	file(CREATE_LINK "${WORK}/resources.toml" "${source}/symlink" SYMBOLIC)
	reject("${PAK}" pack "${source}" -o "${WORK}/symlink.pak")
	file(REMOVE "${source}/symlink")
endif()

set(stub "${WORK}/project")
file(MAKE_DIRECTORY "${stub}")
file(WRITE "${stub}/main.cpp" "int main() { return 0; }\n")
file(WRITE "${stub}/CMakeLists.txt" "
cmake_minimum_required(VERSION 3.24)
project(PackageTest LANGUAGES CXX)
include([=[${MODULE}]=])
add_executable(example main.cpp)
set_target_properties(example PROPERTIES RUNTIME_OUTPUT_DIRECTORY \"\${CMAKE_BINARY_DIR}/bin\")
blah_add_resource_package(TARGET example NAME assets
	CONFIG [=[${WORK}/resources.toml]=] OUTPUT \"\${CMAKE_BINARY_DIR}/assets.pak\")
")
set(build "${WORK}/build")
run("${CMAKE_COMMAND}" -S "${stub}" -B "${build}" -G "${GENERATOR}" "-DBLAH_HOST_PAK_TOOL=${PAK}")
set(stamp "${build}/example-resources-assets.stamp")
set(package "${build}/assets.pak")
run("${CMAKE_COMMAND}" --build "${build}" --config Release)
file(SHA256 "${package}" original)
file(TIMESTAMP "${stamp}" initial "%s")
run("${CMAKE_COMMAND}" -E sleep 1.1)
run("${CMAKE_COMMAND}" --build "${build}" --config Release)
file(TIMESTAMP "${stamp}" unchanged "%s")
if(NOT unchanged STREQUAL initial)
	message(FATAL_ERROR "Unchanged inputs caused a package rebuild")
endif()

file(WRITE "${source}/added.txt" "new")
run("${CMAKE_COMMAND}" --build "${build}" --config Release)
file(SHA256 "${package}" added)
if(added STREQUAL original)
	message(FATAL_ERROR "Added file did not rebuild the archive")
endif()
file(WRITE "${source}/added.txt" "changed")
run("${CMAKE_COMMAND}" --build "${build}" --config Release)
file(SHA256 "${package}" modified)
if(modified STREQUAL added)
	message(FATAL_ERROR "Modified file did not rebuild the archive")
endif()
file(REMOVE "${source}/added.txt")
run("${CMAKE_COMMAND}" --build "${build}" --config Release)
file(SHA256 "${package}" removed)
if(NOT removed STREQUAL original)
	message(FATAL_ERROR "Removed file did not rebuild the archive")
endif()
file(APPEND "${WORK}/resources.toml" "\n# updated configuration\n")
run("${CMAKE_COMMAND}" -E sleep 1.1)
file(TIMESTAMP "${stamp}" before_config "%s")
run("${CMAKE_COMMAND}" --build "${build}" --config Release)
file(TIMESTAMP "${stamp}" after_config "%s")
if(after_config STREQUAL before_config)
	message(FATAL_ERROR "Configuration change did not rerun packaging")
endif()

file(REMOVE "${source}/ignore.tmp")
run("${VFS}" "${source}" "${archive}" "${WORK}/corrupt.pak")
reject("${PAK}" pack "${source}" -o "${WORK}/collision.pak")

if(ATLAS)
	set(source "${WORK}/sprites")
	set(archive "${WORK}/atlas.pak")
	set(atlas_config "${WORK}/atlases.json")
	run("${ATLAS}" fixtures "${source}")
	file(WRITE "${atlas_config}" [=[
{
  "max_size": 2048,
  "padding": 2,
  "extrude": 1,
  "exclude_patterns": ["enemies/**"],
  "groups": [
    {"name": "ui", "max_size": 4096, "include": ["ui/**/*.aseprite", "enemies/**/*.aseprite"]},
    {"name": "environment", "include": ["environment/**/*.aseprite"]}
  ]
}
]=])
	file(WRITE "${WORK}/resources.toml" [=[
[[package]]
name = "assets"
mount = "@assets"
output = "atlas.pak"
directories = ["sprites"]
atlas = "atlases.json"
]=])
	run("${PAK}" pack --config "${WORK}/resources.toml")
	run("${PAK}" verify "${archive}")
	run("${PAK}" pack --config "${WORK}/resources.toml" --package assets -o "${WORK}/second.pak")
	run("${CMAKE_COMMAND}" -E compare_files "${archive}" "${WORK}/second.pak")
	set(loose "${WORK}/loose")
	run("${PAK}" extract "${archive}" -o "${loose}")
	file(GLOB_RECURSE originals RELATIVE "${source}" "${source}/*.aseprite")
	foreach(asset IN LISTS originals)
		run("${CMAKE_COMMAND}" -E compare_files "${source}/${asset}" "${loose}/${asset}")
	endforeach()
	run("${ATLAS}" runtime "${archive}" "${loose}")

	file(WRITE "${source}/__generated.atlases.manifest.json" "collision")
	reject("${PAK}" pack --config "${WORK}/resources.toml")
	file(REMOVE "${source}/__generated.atlases.manifest.json")

	run("${CMAKE_COMMAND}" --build "${build}" --config Release)
	run("${CMAKE_COMMAND}" -E compare_files "${archive}" "${package}")
	set(pages "${package}.atlases")
	file(TIMESTAMP "${pages}/environment_0.png" environment_initial "%s")
	file(TIMESTAMP "${pages}/ui_0.json" ui_initial "%s")
	file(TIMESTAMP "${stamp}" initial "%s")
	run("${CMAKE_COMMAND}" -E sleep 1.1)
	run("${CMAKE_COMMAND}" --build "${build}" --config Release)
	file(TIMESTAMP "${stamp}" unchanged "%s")
	if(NOT unchanged STREQUAL initial)
		message(FATAL_ERROR "Unchanged atlas inputs caused a package rebuild")
	endif()
	run("${ATLAS}" update "${source}")
	run("${CMAKE_COMMAND}" --build "${build}" --config Release)
	file(TIMESTAMP "${pages}/environment_0.png" environment_after "%s")
	file(TIMESTAMP "${pages}/ui_0.json" ui_after "%s")
	if(NOT environment_initial STREQUAL environment_after OR ui_initial STREQUAL ui_after)
		message(FATAL_ERROR "Changed sprite did not rebuild exactly its atlas group")
	endif()
	file(REMOVE "${pages}/ui_0.png")
	run("${CMAKE_COMMAND}" --build "${build}" --config Release)
	if(NOT EXISTS "${pages}/ui_0.png")
		message(FATAL_ERROR "Missing generated page was not rebuilt")
	endif()
	file(REMOVE "${source}/environment/wide.aseprite")
	run("${CMAKE_COMMAND}" --build "${build}" --config Release)
	if(EXISTS "${pages}/environment_0.png" OR EXISTS "${pages}/environment_1.json")
		message(FATAL_ERROR "Stale atlas pages survived source removal")
	endif()
	run("${PAK}" extract "${package}" -o "${WORK}/after")
	if(EXISTS "${WORK}/after/__generated/atlases/environment_0.png")
		message(FATAL_ERROR "Archive contains a stale atlas page")
	endif()
endif()
