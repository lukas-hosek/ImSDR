# SPDX-License-Identifier: MIT
# imgui-bevel - copyright (c) 2026 Lukas Hosek
cmake_minimum_required(VERSION 3.22)
project(imgui_bevel VERSION 0.1.0 LANGUAGES CXX)

option(IMGUI_BEVEL_FONTS "Bundle JetBrains Mono for bevel::LoadDefaultFonts()" ON)
set(IMGUI_BEVEL_IMGUI_TARGET imgui CACHE STRING "The app's Dear ImGui target that imgui-bevel compiles against")

# Defines imgui_bevel_embed_fonts(), which apps may call for their own fonts too
include(cmake/ImGuiBevelEmbedFonts.cmake)

# Built on its own, the library brings its own ImGui and a demo. Inside an app it uses the app's ImGui target, so both
# agree on ImGui's config, and builds nothing else.
if(PROJECT_IS_TOP_LEVEL)
	set(CMAKE_CXX_EXTENSIONS OFF)
	set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
	# Symlinked into the source tree so IntelliSense finds it after every configure
	file(CREATE_LINK
		"${CMAKE_BINARY_DIR}/compile_commands.json"
		"${CMAKE_SOURCE_DIR}/compile_commands.json"
		SYMBOLIC
	)
	if(NOT CMAKE_BUILD_TYPE)
		set(CMAKE_BUILD_TYPE RelWithDebInfo)
	endif()

	option(IMGUI_BEVEL_BUILD_DEMO "Build the demo app (needs GLFW and OpenGL)" ON)
	include(cmake/FetchImGui.cmake)
endif()

# Always static, even with BUILD_SHARED_LIBS: ImGui keeps its state behind one global context pointer, so the controls
# must link into the same binary as the app's ImGui. The linker also leaves the embedded fonts out of apps that never
# call LoadDefaultFonts() only because a static archive pulls in object files on demand.
add_library(imgui_bevel STATIC
	src/Style.cpp
	src/EmSquare.cpp
	src/Paragraph.cpp
	src/Padlock.cpp
	src/Bevel.cpp
	src/KeyGroup.cpp
	src/SegmentedControl.cpp
	src/PushButton.cpp
	src/Checkbox.cpp
	src/StopSlider.cpp
	src/ComboBox.cpp
	src/Form.cpp
	src/GreyedOut.cpp
	src/Popover.cpp
	src/DockWindow.cpp
	src/SidePanel.cpp
	src/Rail.cpp
	src/EtchedPanel.cpp
	src/Splitter.cpp
	src/ScrollBar.cpp
	src/FrequencyDial.cpp
	src/NumberField.cpp
	src/TextField.cpp
	src/EditableList.cpp
	src/LevelMeter.cpp
	src/ScrubBar.cpp
	src/Icons.cpp
	src/ThemeRegistry.cpp
	src/ThemePicker.cpp
)
add_library(imgui_bevel::imgui_bevel ALIAS imgui_bevel)

target_include_directories(imgui_bevel PUBLIC ${PROJECT_SOURCE_DIR}/include)
target_compile_features(imgui_bevel PUBLIC cxx_std_20)
target_link_libraries(imgui_bevel PUBLIC ${IMGUI_BEVEL_IMGUI_TARGET})
# ImVec2/ImVec4 arithmetic operators, for the controls' geometry
target_compile_definitions(imgui_bevel PRIVATE IMGUI_DEFINE_MATH_OPERATORS)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
	target_compile_options(imgui_bevel PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(IMGUI_BEVEL_FONTS)
	target_sources(imgui_bevel PRIVATE src/DefaultFonts.cpp)
	imgui_bevel_embed_fonts(imgui_bevel
		NAMESPACE bevel::detail
		HEADER imgui_bevel/detail/EmbeddedFonts.hpp
		FONTS
			JetBrainsMonoRegularTtf=${PROJECT_SOURCE_DIR}/fonts/JetBrainsMono/JetBrainsMono-Regular.ttf
			JetBrainsMonoSemiBoldTtf=${PROJECT_SOURCE_DIR}/fonts/JetBrainsMono/JetBrainsMono-SemiBold.ttf
			JetBrainsMonoItalicTtf=${PROJECT_SOURCE_DIR}/fonts/JetBrainsMono/JetBrainsMono-Italic.ttf
	)
	# Declares LoadDefaultFonts(), so calling it without the fonts fails to compile rather than to link
	target_compile_definitions(imgui_bevel PUBLIC IMGUI_BEVEL_DEFAULT_FONTS)
endif()

if(PROJECT_IS_TOP_LEVEL AND IMGUI_BEVEL_BUILD_DEMO)
	add_subdirectory(demo)
endif()
