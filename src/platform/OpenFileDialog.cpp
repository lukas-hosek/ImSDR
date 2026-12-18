// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "platform/OpenFileDialog.hpp"

#include "base/Paths.hpp"

#include <SDL3/SDL_dialog.h>
#include <format>
#include <memory>
#include <mutex>

namespace platform
{

struct OpenFileDialog::State final : public base::RefCounted
{
	State(bool isForFolder, std::string name, std::string extensions)
		: isForFolder(isForFolder), fileTypeName(std::move(name)), extensions(std::move(extensions))
	{
	}

	// SDL calls it on any thread
	static void SDLCALL Finish(void* userData, const char* const* files, int)
	{
		const std::unique_ptr<base::Ref<State>> state(static_cast<base::Ref<State>*>(userData));
		const std::scoped_lock lock((*state)->mutex);
		(*state)->isOpen = false;
		if (files == nullptr)
		{
			(*state)->result = std::unexpected(std::format("Could not show the {} dialog: {}",
				(*state)->isForFolder ? "folder" : "file", SDL_GetError()));
		}
		else if (files[0] != nullptr)
			(*state)->result = base::PathFromUtf8(files[0]);
	}

	const bool isForFolder;
	const std::string fileTypeName;
	const std::string extensions;
	const SDL_DialogFileFilter filter = {fileTypeName.c_str(), extensions.c_str()};

	std::mutex mutex;
	bool isOpen = false;
	std::optional<std::expected<std::filesystem::path, std::string>> result;
};

OpenFileDialog::OpenFileDialog(const Window& window, std::string fileTypeName, std::string extensions)
	: _window(window), _state(base::MakeRef<State>(false, std::move(fileTypeName), std::move(extensions)))
{
}

OpenFileDialog::OpenFileDialog(const Window& window) : _window(window), _state(base::MakeRef<State>(true, "", ""))
{
}

OpenFileDialog::~OpenFileDialog() = default;

void OpenFileDialog::Show(const std::filesystem::path& folder)
{
	{
		const std::scoped_lock lock(_state->mutex);
		if (_state->isOpen)
			return;
		_state->isOpen = true;
	}
	// SDL takes the last part of a path without a slash at the end for a file's name
	const std::string location = folder.empty() ? "" : base::ToUtf8(folder / "");
	// Not under the lock: if there is no dialog, SDL says so before it returns
	void* const userData = std::make_unique<base::Ref<State>>(_state).release();
	const char* const start = location.empty() ? nullptr : location.c_str();
	if (_state->isForFolder)
		SDL_ShowOpenFolderDialog(State::Finish, userData, _window.Handle(), start, false);
	else
		SDL_ShowOpenFileDialog(State::Finish, userData, _window.Handle(), &_state->filter, 1, start, false);
}

std::optional<std::expected<std::filesystem::path, std::string>> OpenFileDialog::TakeResult()
{
	const std::scoped_lock lock(_state->mutex);
	return std::exchange(_state->result, std::nullopt);
}

} // namespace platform
