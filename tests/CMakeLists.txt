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
		base/SnapshotTest.cpp base/AlignedBufferTest.cpp base/SimdTest.cpp base/MacrosTest.cpp
	LIBRARIES imsdr_base)
imsdr_add_test(dsp
	SOURCES dsp/ConverterTest.cpp dsp/BlockPoolTest.cpp dsp/BlockStreamTest.cpp dsp/PatternSuppressorTest.cpp
		dsp/RdsTest.cpp dsp/SymbolsTest.cpp support/AllocationCounter.cpp
	LIBRARIES imsdr_dsp)
imsdr_add_test(bitstream
	SOURCES bitstream/BitstreamTest.cpp support/AllocationCounter.cpp
	LIBRARIES imsdr_bitstream)
imsdr_add_test(audio
	SOURCES audio/MixerInputTest.cpp audio/MixerTest.cpp audio/SdlAudioOutTest.cpp
	LIBRARIES imsdr_audio imsdr_sdl_audio SDL3::SDL3-static)
imsdr_add_test(io
	SOURCES io/DiskSpaceTest.cpp io/RecordingFileTest.cpp io/BasebandReaderTest.cpp io/PathPatternTest.cpp
		io/TextFileTest.cpp
	LIBRARIES imsdr_io)
imsdr_add_test(modules
	SOURCES modules/AirspySourceTest.cpp modules/BasebandRecorderTest.cpp modules/FileEnvelopeTest.cpp
		modules/FrontEndProcessorTest.cpp modules/HackRfSourceTest.cpp modules/MetopAhrptChainTest.cpp
		modules/MetopAhrptDecoderTest.cpp modules/MetopAhrptMeterTest.cpp modules/MetopAhrptTest.cpp
		modules/PlayerSourceTest.cpp modules/ProcessingThreadStressTest.cpp modules/ProcessingThreadTest.cpp
		modules/RadioTest.cpp modules/RecordingMacroTest.cpp modules/RecordingSwitchTest.cpp modules/RecordingWriterTest.cpp
		modules/RtlSdrLibraryTest.cpp modules/RtlSdrLossMeterTest.cpp modules/RtlSdrSourceTest.cpp
		modules/SourcePipelineTest.cpp
		support/AllocationCounter.cpp
	LIBRARIES imsdr_modules imsdr_airspy imsdr_hackrf imsdr_metop_ahrpt imsdr_player imsdr_radio imsdr_recorder
		imsdr_rtlsdr)
imsdr_add_test(panels
	SOURCES modules/AirspyPanelTest.cpp modules/BasebandPanelTest.cpp modules/HackRfPanelTest.cpp
		modules/MetopAhrptPanelTest.cpp modules/PlayerPanelTest.cpp modules/RadioPanelTest.cpp
		modules/RecordingTextTest.cpp modules/RtlSdrPanelTest.cpp
	LIBRARIES imsdr_airspy_panel imsdr_hackrf_panel imsdr_metop_ahrpt_panel imsdr_player_panel imsdr_radio_panel
		imsdr_recorder_panel imsdr_rtlsdr_panel)
imsdr_add_test(engine
	SOURCES engine/BookmarkStoreTest.cpp engine/BookmarksTest.cpp engine/DemodulatorsTest.cpp
		engine/ReceiverStateTest.cpp engine/ReceiverTest.cpp
	LIBRARIES imsdr_engine imsdr_metop_ahrpt imsdr_player imsdr_radio)
# ThreadSanitizer can't see into the GPU drivers, and reports false races between their threads
if(NOT IMSDR_SANITIZER STREQUAL "thread")
	imsdr_add_test(gpu SOURCES gpu/SpectrumAnalyzerTest.cpp gpu/WaterfallTest.cpp LIBRARIES imsdr_gpu)
	imsdr_add_test(ui
		SOURCES ui/BandOverlayTest.cpp ui/BookmarkUiTest.cpp ui/ComboBoxTest.cpp
			ui/ConstellationViewTest.cpp ui/ConverterPickerTest.cpp ui/DisplayPopoverTest.cpp
			ui/DockWindowTest.cpp ui/EditableListTest.cpp ui/FormTest.cpp ui/FramePacerTest.cpp
			ui/FrequencyAxisTest.cpp ui/FrequencyDialTest.cpp ui/GreyedOutTest.cpp
			ui/HealthTooltipTest.cpp ui/KeyGroupTest.cpp ui/LevelMeterTest.cpp ui/LiveSpectrumTest.cpp
			ui/ModuleWindowTest.cpp ui/NumberFieldTest.cpp ui/OffsetLockKeyTest.cpp
			ui/OpenRefusedDialogTest.cpp ui/PopoverTest.cpp ui/QuitDialogTest.cpp ui/ScrollBarTest.cpp
			ui/ScrubBarTest.cpp ui/SidePanelTest.cpp ui/SidebarTest.cpp ui/SpectrumNavigationTest.cpp
			ui/SpectrumViewTest.cpp ui/StatusBarTest.cpp ui/TextFieldTest.cpp ui/TextSizeTest.cpp ui/TransportBarTest.cpp
			ui/ViewStateTest.cpp
		LIBRARIES imsdr_ui imsdr_metop_ahrpt_panel imsdr_player imsdr_radio_panel imsdr_recorder_panel)
	set(gpu_test_environment "LSAN_OPTIONS=suppressions=${CMAKE_CURRENT_SOURCE_DIR}/support/gpu-driver-leaks.txt:print_suppressions=0")
	set_tests_properties(gpu ui PROPERTIES
		ENVIRONMENT "${gpu_test_environment}"
		# The messages of Vulkan's validation layer
		FAIL_REGULAR_EXPRESSION "vulkan (error|warning)")
	set(gpu_tool $<TARGET_FILE:imsdr_gpu_tool>)
endif()
imsdr_add_test(platform
	SOURCES platform/AllocatorTest.cpp platform/AppIconTest.cpp platform/FoldersTest.cpp
		platform/ProcessTest.cpp platform/ThreadsTest.cpp
	LIBRARIES imsdr_platform)
target_compile_definitions(test_platform PRIVATE IMSDR_DATA_DIR="${CMAKE_SOURCE_DIR}/data")
imsdr_add_test(app SOURCES app/SessionTest.cpp LIBRARIES imsdr_app)

# Runs one DSP routine over a file, so that pytest can compare it with the numpy reference
add_executable(imsdr_dsp_tool tools/BitstreamRoutines.cpp tools/DspTool.cpp tools/MetopAhrptRoutines.cpp
	tools/SymbolRoutines.cpp)
target_link_libraries(imsdr_dsp_tool PRIVATE imsdr_test_support imsdr_bitstream imsdr_io imsdr_metop_ahrpt imsdr_radio
	glaze)
imsdr_set_compile_options(imsdr_dsp_tool)

# Records a known signal, for the tests that kill it or fill its disk, and what the player plays
add_executable(imsdr_record_tool tools/RecordTool.cpp)
target_link_libraries(imsdr_record_tool PRIVATE imsdr_test_support imsdr_modules imsdr_player imsdr_recorder)
imsdr_set_compile_options(imsdr_record_tool)

# The same for what runs on the GPU
add_executable(imsdr_gpu_tool tools/GpuTool.cpp)
target_link_libraries(imsdr_gpu_tool PRIVATE imsdr_test_support imsdr_gpu)
imsdr_set_compile_options(imsdr_gpu_tool)

set(test_python ${CMAKE_SOURCE_DIR}/.venv/bin/python)
if(EXISTS ${test_python})
	# A worker for each core, which psutil counts without hyperthreads. More than 8 aren't faster, as some tests use
	# several cores by themselves, and 8 take 12 GB together.
	add_test(NAME python COMMAND ${test_python} -m pytest -q -n auto --maxprocesses 8 --dist worksteal
		--ignore ${CMAKE_CURRENT_SOURCE_DIR}/test_recording.py ${CMAKE_CURRENT_SOURCE_DIR})
	# It records in real time, which loses samples while other tests keep all cores busy
	add_test(NAME python_recording COMMAND ${test_python} -m pytest -q ${CMAKE_CURRENT_SOURCE_DIR}/test_recording.py)
	list(JOIN test_launcher " " test_launcher_text)
	# Without a command, the tests for that tool are skipped
	set(python_test_environment
		"IMSDR_DSP_TOOL=${test_launcher_text} $<TARGET_FILE:imsdr_dsp_tool>"
		"IMSDR_GPU_TOOL=${gpu_tool}"
		"IMSDR_RECORD_TOOL=${test_launcher_text} $<TARGET_FILE:imsdr_record_tool>"
		"IMSDR_SANITIZER=${IMSDR_SANITIZER}"
		"OPENBLAS_NUM_THREADS=1"
		${gpu_test_environment})
	# CTest's default of 25 minutes may be too short for an old laptop, or for a build with a sanitizer
	set_tests_properties(python python_recording PROPERTIES ENVIRONMENT "${python_test_environment}" TIMEOUT 7200)
	set_tests_properties(python_recording PROPERTIES RUN_SERIAL ON)
else()
	message(WARNING "No .venv, so the Python tests are left out. README.md says how to set it up")
endif()

add_executable(imsdr_benchmark tools/Benchmark.cpp)
target_link_libraries(imsdr_benchmark PRIVATE imsdr_test_support imsdr_bitstream imsdr_dsp imsdr_gpu
	imsdr_metop_ahrpt imsdr_radio)
imsdr_set_compile_options(imsdr_benchmark)

# Receive with the SDR that is plugged in. They aren't tests, as they need the hardware
add_executable(imsdr_hackrf_tool tools/HackRfTool.cpp)
target_link_libraries(imsdr_hackrf_tool PRIVATE imsdr_test_support imsdr_hackrf imsdr_platform)
imsdr_set_compile_options(imsdr_hackrf_tool)
add_executable(imsdr_airspy_tool tools/AirspyTool.cpp)
target_link_libraries(imsdr_airspy_tool PRIVATE imsdr_test_support imsdr_airspy imsdr_platform)
imsdr_set_compile_options(imsdr_airspy_tool)
add_executable(imsdr_rtlsdr_tool tools/RtlSdrTool.cpp)
target_link_libraries(imsdr_rtlsdr_tool PRIVATE imsdr_test_support imsdr_rtlsdr imsdr_platform)
imsdr_set_compile_options(imsdr_rtlsdr_tool)
