# SPDX-License-Identifier: MIT
# imgui-bevel - copyright (c) 2026 Lukas Hosek
#
# Standalone builds only: fetches Dear ImGui and builds its core as the static `imgui` target the library compiles
# against. The core is all the library needs; the demo adds the GLFW/OpenGL3 backends itself, so building only the
# library needs no GLFW.
include(FetchContent)

FetchContent_Declare(imgui
	GIT_REPOSITORY https://github.com/ocornut/imgui.git
	GIT_TAG v1.92.8
	GIT_SHALLOW TRUE
)
# ImGui has no CMakeLists.txt, so this only downloads it
FetchContent_MakeAvailable(imgui)

add_library(imgui STATIC
	${imgui_SOURCE_DIR}/imgui.cpp
	${imgui_SOURCE_DIR}/imgui_draw.cpp
	${imgui_SOURCE_DIR}/imgui_tables.cpp
	${imgui_SOURCE_DIR}/imgui_widgets.cpp
)
target_include_directories(imgui SYSTEM PUBLIC ${imgui_SOURCE_DIR})
