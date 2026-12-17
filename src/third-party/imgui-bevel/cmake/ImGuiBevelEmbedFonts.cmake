# SPDX-License-Identifier: MIT
# imgui-bevel - copyright (c) 2026 Lukas Hosek
#
# imgui_bevel_embed_fonts(<target> NAMESPACE <c++ namespace> HEADER <include path> FONTS <Accessor>=<file.ttf> ...)
#
# Compiles font files into <target>, so the app needs no font files at runtime. Generates the header HEADER, which
# declares `std::span<const unsigned char> <Accessor>()` in NAMESPACE for each font, and a .cpp beside it that holds the
# bytes. Both go under ${CMAKE_CURRENT_BINARY_DIR}/generated, a private include directory of the target, so the target
# includes the header as `#include "<HEADER>"`. Relative font paths are relative to the calling CMakeLists.txt.
include_guard(GLOBAL)

function(imgui_bevel_embed_fonts target)
	cmake_parse_arguments(PARSE_ARGV 1 ARG "" "NAMESPACE;HEADER" "FONTS")
	if(NOT ARG_NAMESPACE OR NOT ARG_HEADER OR NOT ARG_FONTS)
		message(FATAL_ERROR "imgui_bevel_embed_fonts(${target}) needs NAMESPACE, HEADER and FONTS")
	endif()

	set(generatedDir ${CMAKE_CURRENT_BINARY_DIR}/generated)
	set(header ${generatedDir}/${ARG_HEADER})
	string(REGEX REPLACE "\\.[^./]*$" ".cpp" source "${header}")
	set(script ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/EmbedFonts.cmake)

	set(fontEntries "")
	set(fontFiles "")
	foreach(entry IN LISTS ARG_FONTS)
		if(NOT entry MATCHES "^([A-Za-z_][A-Za-z0-9_]*)=(.+)$")
			message(FATAL_ERROR "imgui_bevel_embed_fonts(${target}): '${entry}' is not <Accessor>=<file>")
		endif()
		set(accessor ${CMAKE_MATCH_1})
		cmake_path(ABSOLUTE_PATH CMAKE_MATCH_2 BASE_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR} OUTPUT_VARIABLE file)
		list(APPEND fontEntries "${accessor}=${file}")
		list(APPEND fontFiles ${file})
	endforeach()
	# A CMake list can't cross the command line intact, so the entries travel joined by '|'
	list(JOIN fontEntries "|" fontsArgument)

	add_custom_command(
		OUTPUT ${header} ${source}
		COMMAND ${CMAKE_COMMAND}
			-DFONTS=${fontsArgument}
			-DNAMESPACE=${ARG_NAMESPACE}
			-DINCLUDE=${ARG_HEADER}
			-DHEADER=${header}
			-DSOURCE=${source}
			-P ${script}
		DEPENDS ${fontFiles} ${script}
		COMMENT "Embedding fonts in ${ARG_HEADER}"
		VERBATIM
	)
	target_sources(${target} PRIVATE ${header} ${source})
	target_include_directories(${target} PRIVATE ${generatedDir})
endfunction()
