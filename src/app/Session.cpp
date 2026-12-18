// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "app/Session.hpp"

#include "io/TextFile.hpp"
#include "modules/SettingsJson.hpp"

#include <system_error>

namespace app
{

// As in the file. The parts stay texts, so that each can fall back to its defaults on its own.
struct SavedSession
{
	int version = 1;
	platform::WindowState window;
	glz::raw_json view;
	glz::raw_json receiver;
};

std::expected<Session, std::string> SessionFile::Load() const
{
	std::error_code error;
	if (!std::filesystem::exists(_path, error) && !error)
		return Session();
	const auto parse = [](const std::string& json)
	{
		return modules::SettingsFromJson<SavedSession>(json).transform_error([](const std::string& reason)
		{
			return "The session file is damaged: " + reason;
		});
	};
	return io::ReadTextFile(_path, "The session file").and_then(parse).transform([](const SavedSession& saved)
	{
		return Session{saved.window, saved.view.str, saved.receiver.str};
	});
}

std::expected<void, std::string> SessionFile::Save(const Session& session) const
{
	std::error_code ignored; // Writing fails then, and tells why
	std::filesystem::create_directories(_path.parent_path(), ignored);
	const SavedSession saved = {.window = session.window, .view = {session.view}, .receiver = {session.receiver}};
	return io::ReplaceTextFile(_path, modules::SettingsToJson(saved));
}

std::filesystem::path SessionFile::KeepCopy() const
{
	std::filesystem::path copy = _path;
	copy += ".broken";
	std::error_code error;
	std::filesystem::copy_file(_path, copy, std::filesystem::copy_options::overwrite_existing, error);
	return error ? std::filesystem::path() : copy;
}

} // namespace app
