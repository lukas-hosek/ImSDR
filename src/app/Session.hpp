// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "platform/Window.hpp"

#include <expected>
#include <filesystem>
#include <string>

namespace app
{

// What ImSDR remembers from one start to the next
struct Session
{
	platform::WindowState window;
	// Each as JSON, empty if there is none, as at the first start
	std::string view; // a ui::ViewState
	std::string receiver; // of engine::Receiver::SaveState()
};

class SessionFile final
{
public:
	explicit SessionFile(std::filesystem::path path) : _path(std::move(path)) {}

	// Without a file, as at the first start, the session is empty
	std::expected<Session, std::string> Load() const;
	std::expected<void, std::string> Save(const Session& session) const;
	// Beside the file, for one that couldn't be read completely: the next Save() would lose the rest of it. Returns
	// where the copy is, empty if it can't be made.
	std::filesystem::path KeepCopy() const;

private:
	const std::filesystem::path _path;
};

} // namespace app
