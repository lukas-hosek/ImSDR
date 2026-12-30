# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek

# One library per folder, so a folder can only use the libraries that it links: code that shouldn't see ImGui, SDL or
# Vulkan doesn't find their headers. Headers are included relative to src/, as in "gpu/Device.hpp".
function(imsdr_add_library name)
	cmake_parse_arguments(PARSE_ARGV 1 arg "" "" "SOURCES;PUBLIC;PRIVATE")
	add_library(imsdr_${name} STATIC ${arg_SOURCES})
	target_include_directories(imsdr_${name} PUBLIC ${CMAKE_SOURCE_DIR}/src)
	target_link_libraries(imsdr_${name} PUBLIC ${arg_PUBLIC} PRIVATE ${arg_PRIVATE})
	imsdr_set_compile_options(imsdr_${name})
endfunction()

# Every target gets the same instruction set: the linker keeps only one copy of an inline function, from any of them
function(imsdr_set_compile_options target)
	if(MSVC)
		target_compile_options(${target} PRIVATE /W4 /arch:AVX2)
	else()
		# Designated initializers leave fields out on purpose, above all in Vulkan's structs
		target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Wno-missing-field-initializers -mavx2 -mfma)
	endif()
endfunction()

add_subdirectory(base)
add_subdirectory(dsp)
add_subdirectory(bitstream)
add_subdirectory(audio)
add_subdirectory(io)
add_subdirectory(modules)
add_subdirectory(engine)
add_subdirectory(platform)
add_subdirectory(gpu)
add_subdirectory(ui)
add_subdirectory(app)

add_executable(imsdr main.cpp)
target_link_libraries(imsdr PRIVATE imsdr_app)
imsdr_set_compile_options(imsdr)
set_target_properties(imsdr PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})

# The binary, and the launcher's entry with the icon
include(GNUInstallDirs)
install(TARGETS imsdr RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES ${CMAKE_SOURCE_DIR}/data/imsdr.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES ${CMAKE_SOURCE_DIR}/data/imsdr.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
