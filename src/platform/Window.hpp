// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <string>
#include <utility>
#include <vector>
#include <vulkan/vulkan_core.h>

struct SDL_Window;
union SDL_Event;

namespace platform
{

// How the window comes back at the next start
struct WindowState
{
	// At 1x scale, while it isn't maximised. The default is the size that the UI is designed for.
	float width = 1440;
	float height = 900;
	bool isMaximized = false;
};

// The application's one window. All window chrome goes through here: v1 uses the system's title bar, and a custom one
// may replace it later.
class Window final
{
public:
	// The window grows with the display's scale, but never past its usable area. It starts hidden, so it doesn't show
	// up before there is something to draw.
	Window(const std::string& title, const WindowState& state);
	~Window();
	Window(const Window&) = delete;
	Window& operator=(const Window&) = delete;

	void Show();

	// Fills in the next pending event; false when there is none
	bool PollEvent(SDL_Event& event);
	// Sleeps until an event arrives or the timeout passes, leaving the event for PollEvent
	void WaitForEvent(int timeoutMilliseconds);

	// Whether the user, or the system, has asked to close the window since the last call
	[[nodiscard]] bool TakeCloseRequest() noexcept { return std::exchange(_closeRequested, false); }
	[[nodiscard]] bool IsMinimized() const;
	[[nodiscard]] WindowState GetState() const;
	// The drawable size in physical pixels
	[[nodiscard]] VkExtent2D PixelSize() const;
	// How much larger than 1x the UI has to be drawn, in the window's own coordinates
	[[nodiscard]] float UiScale() const;
	// Of the display that the window is on, in Hz; 60 when the display doesn't tell
	[[nodiscard]] float RefreshRate() const;

	[[nodiscard]] std::vector<const char*> RequiredVulkanExtensions() const;
	// The caller owns the surface
	[[nodiscard]] VkSurfaceKHR CreateVulkanSurface(VkInstance instance) const;

	[[nodiscard]] SDL_Window* Handle() const noexcept { return _window; }

private:
	// Of the plate Logos. Without it, the window has the desktop's default icon.
	void SetIcon();

	SDL_Window* _window = nullptr;
	// Its size while it isn't maximised, in its own coordinates
	int _restoredWidth;
	int _restoredHeight;
	bool _closeRequested = false;
};

} // namespace platform
