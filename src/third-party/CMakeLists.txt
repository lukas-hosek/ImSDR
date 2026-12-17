# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek

# Static, so the binary doesn't depend on an installed SDL. SDL still loads X11, Wayland and the audio servers at run
# time, so it starts on machines that lack some of them.
set(SDL_SHARED OFF)
set(SDL_STATIC ON)
set(SDL_TEST_LIBRARY OFF)
add_subdirectory(SDL EXCLUDE_FROM_ALL)

# Its own target, so the project's warning flags don't apply to it
add_library(imgui STATIC
	imgui/imgui.cpp
	imgui/imgui_draw.cpp
	imgui/imgui_tables.cpp
	imgui/imgui_widgets.cpp
	imgui/backends/imgui_impl_sdl3.cpp
	imgui/backends/imgui_impl_vulkan.cpp
)
target_include_directories(imgui SYSTEM PUBLIC imgui imgui/backends)
target_link_libraries(imgui PUBLIC SDL3::SDL3-static Vulkan::Vulkan)
# ImVec2/ImVec4 arithmetic operators, for the views that draw their own geometry
target_compile_definitions(imgui PUBLIC IMGUI_DEFINE_MATH_OPERATORS)

# Only headers. Its own CMakeLists.txt needs a newer CMake than this project.
add_library(glaze INTERFACE)
target_include_directories(glaze SYSTEM INTERFACE glaze/include)

# Builds against the imgui target above
add_subdirectory(imgui-bevel)
