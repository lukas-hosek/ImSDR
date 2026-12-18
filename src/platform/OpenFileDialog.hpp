// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "base/RefCounted.hpp"
#include "platform/Window.hpp"

#include <expected>
#include <filesystem>
#include <optional>
#include <string>

namespace platform
{

// Lets the user pick a file or a folder in the system's own dialog. The app goes on running beside it.
class OpenFileDialog final
{
public:
	// For a file. The extensions are separated by semicolons and have no dots: "jpg;png"
	OpenFileDialog(const Window& window, std::string fileTypeName, std::string extensions);
	// For a folder
	explicit OpenFileDialog(const Window& window);
	~OpenFileDialog();

	// Starts in the given folder, or wherever the system likes if it is empty. Does nothing while the dialog is open.
	void Show(const std::filesystem::path& folder);

	// Once for each time the user picked one, or the dialog couldn't be shown. Nothing if it was cancelled.
	std::optional<std::expected<std::filesystem::path, std::string>> TakeResult();

private:
	struct State;

	const Window& _window;
	const base::Ref<State> _state; // shared with the open dialog, which may outlive this object
};

} // namespace platform
