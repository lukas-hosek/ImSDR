// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "platform/Window.hpp"

#include "platform/AppIcon.hpp"

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <format>
#include <stdexcept>

namespace platform
{

// The most common rate, for a display that doesn't tell its own
constexpr float kUnknownRefreshRate = 60.0f;
// So that a saved size can't hide the window
constexpr float kMinSavedSize = 200.0f;
constexpr float kMaxSavedSize = 20000.0f;

// On X11 the window manager gets only the first size, and scales it. A compositor on Wayland picks the one that fits.
constexpr int kWindowIconSize = 64;
constexpr std::array kAlternateWindowIconSizes{16, 24, 32, 48, 128};

static SDL_Surface* CreateWindowIconSurface(int size)
{
	SDL_Surface* const surface = SDL_CreateSurface(size, size, SDL_PIXELFORMAT_RGBA32);
	if (surface == nullptr)
		return nullptr;
	const std::vector<uint8_t> pixels = RenderAppIcon(size);
	const size_t rowBytes = static_cast<size_t>(size) * 4;
	for (size_t row = 0; row < static_cast<size_t>(size); ++row)
	{
		std::memcpy(static_cast<uint8_t*>(surface->pixels) + row * static_cast<size_t>(surface->pitch),
			pixels.data() + row * rowBytes, rowBytes);
	}
	return surface;
}

[[noreturn]] void ThrowSdlError(const char* action)
{
	throw std::runtime_error(std::format("{}: {}", action, SDL_GetError()));
}

Window::Window(const std::string& title, const WindowState& state)
{
	// The identifier becomes the window class, by which desktops match the window to its .desktop entry
	SDL_SetAppMetadata(title.c_str(), nullptr, "imsdr");
	// Otherwise SDL sends a second event with the last window, which would look like a second request
	SDL_SetHint(SDL_HINT_QUIT_ON_LAST_WINDOW_CLOSE, "0");
	if (!SDL_Init(SDL_INIT_VIDEO))
		ThrowSdlError("Could not initialise SDL");

	const SDL_DisplayID display = SDL_GetPrimaryDisplay();
	float scale = SDL_GetDisplayContentScale(display);
	if (scale <= 0.0f)
		scale = 1.0f;
	_restoredWidth = static_cast<int>(std::lround(std::clamp(state.width, kMinSavedSize, kMaxSavedSize) * scale));
	_restoredHeight = static_cast<int>(std::lround(std::clamp(state.height, kMinSavedSize, kMaxSavedSize) * scale));
	SDL_Rect usable;
	if (SDL_GetDisplayUsableBounds(display, &usable))
	{
		_restoredWidth = std::min(_restoredWidth, usable.w);
		_restoredHeight = std::min(_restoredHeight, usable.h);
	}

	_window = SDL_CreateWindow(title.c_str(), _restoredWidth, _restoredHeight,
		SDL_WINDOW_VULKAN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIDDEN | SDL_WINDOW_HIGH_PIXEL_DENSITY |
			(state.isMaximized ? SDL_WINDOW_MAXIMIZED : 0));
	if (_window == nullptr)
	{
		const std::string error = SDL_GetError();
		SDL_Quit();
		throw std::runtime_error("Could not create the window: " + error);
	}
	SetIcon();
}

Window::~Window()
{
	SDL_DestroyWindow(_window);
	SDL_Quit();
}

void Window::SetIcon()
{
	SDL_Surface* const icon = CreateWindowIconSurface(kWindowIconSize);
	if (icon == nullptr)
		return;
	for (const int size : kAlternateWindowIconSizes)
	{
		SDL_Surface* const image = CreateWindowIconSurface(size);
		if (image == nullptr)
			continue;
		SDL_AddSurfaceAlternateImage(icon, image);
		// The icon holds its own reference
		SDL_DestroySurface(image);
	}
	// SDL keeps a copy
	SDL_SetWindowIcon(_window, icon);
	SDL_DestroySurface(icon);
}

void Window::Show() { SDL_ShowWindow(_window); }

bool Window::PollEvent(SDL_Event& event)
{
	if (!SDL_PollEvent(&event))
		return false;
	if (event.type == SDL_EVENT_QUIT || event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED)
		_closeRequested = true;
	// The system says that the window is maximised before it tells the new size
	constexpr SDL_WindowFlags kOtherSize = SDL_WINDOW_MAXIMIZED | SDL_WINDOW_FULLSCREEN | SDL_WINDOW_MINIMIZED;
	if (event.type == SDL_EVENT_WINDOW_RESIZED && (SDL_GetWindowFlags(_window) & kOtherSize) == 0)
	{
		_restoredWidth = event.window.data1;
		_restoredHeight = event.window.data2;
	}
	return true;
}

void Window::WaitForEvent(int timeoutMilliseconds) { SDL_WaitEventTimeout(nullptr, timeoutMilliseconds); }

bool Window::IsMinimized() const { return (SDL_GetWindowFlags(_window) & SDL_WINDOW_MINIMIZED) != 0; }

WindowState Window::GetState() const
{
	const float scale = UiScale();
	return {
		.width = static_cast<float>(_restoredWidth) / scale,
		.height = static_cast<float>(_restoredHeight) / scale,
		.isMaximized = (SDL_GetWindowFlags(_window) & SDL_WINDOW_MAXIMIZED) != 0,
	};
}

VkExtent2D Window::PixelSize() const
{
	int width = 0;
	int height = 0;
	SDL_GetWindowSizeInPixels(_window, &width, &height);
	return {static_cast<uint32_t>(width), static_cast<uint32_t>(height)};
}

float Window::RefreshRate() const
{
	const SDL_DisplayMode* const mode = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(_window));
	return mode != nullptr && mode->refresh_rate > 0 ? mode->refresh_rate : kUnknownRefreshRate;
}

float Window::UiScale() const
{
	// The display scale covers both the desktop's scaling and the pixel density. ImGui handles the density itself.
	const float density = SDL_GetWindowPixelDensity(_window);
	const float scale = SDL_GetWindowDisplayScale(_window);
	return density > 0.0f && scale > 0.0f ? scale / density : 1.0f;
}

std::vector<const char*> Window::RequiredVulkanExtensions() const
{
	uint32_t count = 0;
	const char* const* const names = SDL_Vulkan_GetInstanceExtensions(&count);
	if (names == nullptr)
		ThrowSdlError("Could not query the Vulkan extensions for the window");
	return {names, names + count};
}

VkSurfaceKHR Window::CreateVulkanSurface(VkInstance instance) const
{
	VkSurfaceKHR surface = VK_NULL_HANDLE;
	if (!SDL_Vulkan_CreateSurface(_window, instance, nullptr, &surface))
		ThrowSdlError("Could not create the Vulkan surface");
	return surface;
}

} // namespace platform
