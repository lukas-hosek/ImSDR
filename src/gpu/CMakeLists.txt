# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
imsdr_add_library(gpu
	SOURCES Buffer.cpp Check.cpp CommandRing.cpp ComputePipeline.cpp Constellation.cpp Device.cpp Image.cpp
		Instance.cpp SpectrumAnalyzer.cpp Surface.cpp Swapchain.cpp Waterfall.cpp
	PUBLIC imsdr_dsp Vulkan::Vulkan)

# Compiles a shader to SPIR-V, as an initializer that the C++ code includes into an array
function(imsdr_add_shader target shader)
	set(output ${CMAKE_CURRENT_BINARY_DIR}/${shader}.inc)
	cmake_path(GET output PARENT_PATH folder)
	file(MAKE_DIRECTORY ${folder})
	add_custom_command(
		OUTPUT ${output}
		COMMAND Vulkan::glslc --target-env=vulkan1.3 -O -Werror -mfmt=c -MD -MF ${output}.d -MT ${output}
			-o ${output} ${CMAKE_CURRENT_SOURCE_DIR}/${shader}
		DEPENDS ${shader}
		DEPFILE ${output}.d
		COMMENT "Compiling ${shader}"
		VERBATIM)
	target_sources(${target} PRIVATE ${output})
	target_include_directories(${target} PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
endfunction()

foreach(shader FftColumns FftRows FinishLine AddToRow DrawWaterfall AddDots DrawDots)
	imsdr_add_shader(imsdr_gpu shaders/${shader}.comp)
endforeach()
