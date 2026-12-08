include_guard(GLOBAL)
include(GNUInstallDirs)

set(NOON_ATLAS_JSON_INCLUDE_DIR "" CACHE PATH "Directory containing nlohmann/json.hpp for texture atlases")
set(NOON_HOST_PAK_TOOL "" CACHE FILEPATH "Path to a host-native noon-pak executable")

function(_noon_get_pak_tool command dependency)
	if(NOON_HOST_PAK_TOOL)
		get_filename_component(tool "${NOON_HOST_PAK_TOOL}" ABSOLUTE)
		if(NOT EXISTS "${tool}")
			message(FATAL_ERROR "NOON_HOST_PAK_TOOL does not exist: ${tool}")
		endif()
		set(dep "${tool}")
	elseif(CMAKE_CROSSCOMPILING)
		if(NOT TARGET noon_host_pak)
			include(ExternalProject)
			set(binary_dir "${CMAKE_BINARY_DIR}/noon-host-pak")
			set(suffix "")
			if(CMAKE_HOST_WIN32)
				set(suffix ".exe")
			endif()
			set(executable "${binary_dir}/bin/noon-pak${suffix}")
			set(atlas_args "")
			if(NOON_ATLAS_JSON_INCLUDE_DIR)
				FetchContent_GetProperties(glm SOURCE_DIR glm_host_source)
				list(APPEND atlas_args
					"-DNOON_ATLAS_JSON_INCLUDE_DIR=${NOON_ATLAS_JSON_INCLUDE_DIR}"
					"-DFETCHCONTENT_SOURCE_DIR_GLM=${glm_host_source}")
			endif()
			ExternalProject_Add(noon_host_pak
				SOURCE_DIR "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../tools/pak"
				BINARY_DIR "${binary_dir}"
				CONFIGURE_COMMAND "${CMAKE_COMMAND}" -E env --unset=CC --unset=CXX
					--unset=CMAKE_TOOLCHAIN_FILE "${CMAKE_COMMAND}" -S <SOURCE_DIR>
					-B <BINARY_DIR> -G "${CMAKE_GENERATOR}"
					"-DCMAKE_BUILD_TYPE=Release" ${atlas_args}
					"-DNOON_PAK_OUTPUT_DIR=${binary_dir}/bin"
				BUILD_COMMAND "${CMAKE_COMMAND}" --build <BINARY_DIR> --config Release
				BUILD_BYPRODUCTS "${executable}"
				BUILD_ALWAYS TRUE
				INSTALL_COMMAND ""
			)
			set_property(TARGET noon_host_pak PROPERTY NOON_PAK_EXECUTABLE "${executable}")
		endif()
		get_property(tool TARGET noon_host_pak PROPERTY NOON_PAK_EXECUTABLE)
		set(dep noon_host_pak "${tool}")
	else()
		set(tool "$<TARGET_FILE:noon-pak>")
		set(dep noon-pak)
	endif()
	set(${command} "${tool}" PARENT_SCOPE)
	set(${dependency} "${dep}" PARENT_SCOPE)
endfunction()

function(noon_add_resource_package)
	cmake_parse_arguments(PARSE_ARGV 0 P "NO_INSTALL"
		"TARGET;NAME;MOUNT;OUTPUT;CONFIG;WEB_PATH;INSTALL_DESTINATION;ATLAS_CONFIG" "DIRECTORIES;INCLUDE;EXCLUDE")
	if(P_UNPARSED_ARGUMENTS OR P_KEYWORDS_MISSING_VALUES OR NOT P_TARGET OR NOT P_NAME OR NOT P_OUTPUT)
		message(FATAL_ERROR "noon_add_resource_package requires TARGET, NAME and OUTPUT")
	endif()
	if(NOT TARGET "${P_TARGET}")
		message(FATAL_ERROR "Unknown resource package target: ${P_TARGET}")
	endif()

	get_filename_component(output "${P_OUTPUT}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_BINARY_DIR}")
	get_filename_component(filename "${output}" NAME)
	set(depends "")
	if(P_CONFIG)
		if(P_DIRECTORIES OR P_INCLUDE OR P_EXCLUDE OR P_MOUNT)
			message(FATAL_ERROR "Put directories, filters and mount settings in the package configuration")
		endif()
		get_filename_component(config "${P_CONFIG}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
		set(args --config "${config}" --package "${P_NAME}")
		list(APPEND depends "${config}")
	else()
		if(NOT P_MOUNT OR NOT P_DIRECTORIES)
			message(FATAL_ERROR "Direct packaging requires MOUNT and DIRECTORIES")
		endif()
		set(args --mount "${P_MOUNT}")
		foreach(directory IN LISTS P_DIRECTORIES)
			get_filename_component(directory "${directory}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
			list(APPEND args "${directory}")
		endforeach()
		foreach(pattern IN LISTS P_INCLUDE)
			list(APPEND args --include "${pattern}")
		endforeach()
		foreach(pattern IN LISTS P_EXCLUDE)
			list(APPEND args --exclude "${pattern}")
		endforeach()
	endif()

	if(P_ATLAS_CONFIG)
		get_filename_component(atlas_config "${P_ATLAS_CONFIG}" ABSOLUTE
			BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
		list(APPEND args --atlas "${atlas_config}")
		list(APPEND depends "${atlas_config}")
	endif()

	_noon_get_pak_tool(tool tool_dependencies)
	set(package_target "${P_TARGET}-resources-${P_NAME}")
	set(stamp "${CMAKE_CURRENT_BINARY_DIR}/${package_target}.stamp")
	set(depfile "${stamp}.d")
	# The argument file triggers rebuilds after declaration changes with Make as well as Ninja.
	set(arguments "${stamp}.args")
	file(GENERATE OUTPUT "${arguments}" CONTENT "${args}\n${output}\n")
	add_custom_command(OUTPUT "${stamp}" "${output}"
		COMMAND "${tool}" pack ${args} -o "${output}" --depfile "${depfile}" --dep-target "${stamp}"
		COMMAND "${CMAKE_COMMAND}" -E touch "${stamp}"
		DEPENDS ${tool_dependencies} ${depends} "${arguments}"
		DEPFILE "${depfile}"
		VERBATIM
	)
	if(EMSCRIPTEN)
		if(NOT P_WEB_PATH)
			set(P_WEB_PATH "/${filename}")
		endif()
		add_custom_target("${package_target}" DEPENDS "${stamp}" "${output}")
		target_link_options("${P_TARGET}" PRIVATE "SHELL:--preload-file \"${output}@${P_WEB_PATH}\"")
		set_property(TARGET "${P_TARGET}" APPEND PROPERTY LINK_DEPENDS "${output}")
	else()
		add_custom_target("${package_target}"
			COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:${P_TARGET}>"
			COMMAND "${CMAKE_COMMAND}" -E copy_if_different
				"${output}" "$<TARGET_FILE_DIR:${P_TARGET}>/${filename}"
			DEPENDS "${stamp}" "${output}"
			VERBATIM
		)
	endif()
	add_dependencies("${P_TARGET}" "${package_target}")

	if(NOT P_NO_INSTALL)
		if(NOT P_INSTALL_DESTINATION)
			set(P_INSTALL_DESTINATION "${CMAKE_INSTALL_BINDIR}")
		endif()
		install(FILES "${output}" DESTINATION "${P_INSTALL_DESTINATION}")
	endif()
endfunction()
