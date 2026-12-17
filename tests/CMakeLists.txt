# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek

if(IMSDR_SANITIZER STREQUAL "thread")
	# ThreadSanitizer crashes at startup on newer kernels unless address randomisation is off
	set(test_launcher setarch -R)
endif()

add_library(imsdr_test_support STATIC support/Test.cpp)
target_include_directories(imsdr_test_support PUBLIC ${CMAKE_SOURCE_DIR}/src ${CMAKE_CURRENT_SOURCE_DIR})
imsdr_set_compile_options(imsdr_test_support)

# One test program per library in src/
function(imsdr_add_test name)
	cmake_parse_arguments(PARSE_ARGV 1 arg "" "" "SOURCES;LIBRARIES")
	add_executable(test_${name} ${arg_SOURCES})
	target_link_libraries(test_${name} PRIVATE imsdr_test_support ${arg_LIBRARIES})
	imsdr_set_compile_options(test_${name})
	add_test(NAME ${name} COMMAND ${test_launcher} $<TARGET_FILE:test_${name}>)
endfunction()

imsdr_add_test(support SOURCES support/SupportTest.cpp)
imsdr_add_test(base
	SOURCES base/RefCountedTest.cpp base/FixedStringTest.cpp base/TripleBufferTest.cpp base/SpscQueueTest.cpp
		base/SnapshotTest.cpp base/AlignedBufferTest.cpp base/SimdTest.cpp
	LIBRARIES imsdr_base)
imsdr_add_test(dsp SOURCES dsp/ConverterTest.cpp dsp/BlockPoolTest.cpp dsp/BlockStreamTest.cpp LIBRARIES imsdr_dsp)
imsdr_add_test(io SOURCES io/SigMfReaderTest.cpp LIBRARIES imsdr_io)
imsdr_add_test(modules
	SOURCES modules/FrontEndProcessorTest.cpp modules/PlayerSourceTest.cpp modules/ProcessingThreadTest.cpp
	LIBRARIES imsdr_modules imsdr_player)
imsdr_add_test(platform SOURCES platform/ThreadsTest.cpp LIBRARIES imsdr_platform)

# Runs one DSP routine over a file, so that pytest can compare it with the numpy reference
add_executable(imsdr_dsp_tool tools/DspTool.cpp)
target_link_libraries(imsdr_dsp_tool PRIVATE imsdr_io)
imsdr_set_compile_options(imsdr_dsp_tool)

set(test_python ${CMAKE_SOURCE_DIR}/.venv/bin/python)
if(EXISTS ${test_python})
	add_test(NAME python COMMAND ${test_python} -m pytest -q ${CMAKE_CURRENT_SOURCE_DIR})
	list(JOIN test_launcher " " test_launcher_text)
	set_tests_properties(python PROPERTIES
		ENVIRONMENT "IMSDR_DSP_TOOL=${test_launcher_text} $<TARGET_FILE:imsdr_dsp_tool>")
else()
	message(WARNING "No .venv, so the Python tests are left out. README.md says how to set it up")
endif()

add_executable(imsdr_benchmark tools/Benchmark.cpp)
target_link_libraries(imsdr_benchmark PRIVATE imsdr_dsp)
imsdr_set_compile_options(imsdr_benchmark)
