# SPDX-License-Identifier: MIT
# imgui-bevel - copyright (c) 2026 Lukas Hosek
#
# The demo app, built only with the standalone build: it needs the fetched ImGui's backends.
find_package(PkgConfig REQUIRED)
pkg_check_modules(GLFW REQUIRED IMPORTED_TARGET glfw3)
find_package(OpenGL REQUIRED)

add_executable(imgui_bevel_demo
	main.cpp
	${imgui_SOURCE_DIR}/backends/imgui_impl_glfw.cpp
	${imgui_SOURCE_DIR}/backends/imgui_impl_opengl3.cpp
)
target_include_directories(imgui_bevel_demo SYSTEM PRIVATE ${imgui_SOURCE_DIR}/backends)
target_link_libraries(imgui_bevel_demo PRIVATE imgui_bevel PkgConfig::GLFW OpenGL::GL)
target_compile_definitions(imgui_bevel_demo PRIVATE IMGUI_DEFINE_MATH_OPERATORS)
# The strict warnings for the demo's own code only, not for ImGui's backends
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
	set_source_files_properties(main.cpp PROPERTIES COMPILE_OPTIONS "-Wall;-Wextra;-Wpedantic")
endif()
