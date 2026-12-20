// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "base/Paths.hpp"

#include <cstdint>
#include <expected>
#include <filesystem>
#include <string>
#include <string_view>

#include <glaze/glaze.hpp>

// Turns a module's settings into JSON and back. Only for .cpp files: Glaze compiles slowly.
// An enum is written as a number, unless a glz::meta gives its values names. Stored ones need names, so that their
// order may change.

// Glaze doesn't know paths
template <>
struct glz::to<glz::JSON, std::filesystem::path>
{
	template <auto Options>
	static void op(const std::filesystem::path& path, auto&&... arguments) noexcept
	{
		std::string text = base::ToUtf8(path);
		// JSON can't hold a name in another encoding, and nothing could be read back. So only the file is forgotten.
		if (!validate_utf8(text.data(), text.size()))
			text.clear();
		serialize<JSON>::op<Options>(text, arguments...);
	}
};

template <>
struct glz::from<glz::JSON, std::filesystem::path>
{
	template <auto Options>
	static void op(std::filesystem::path& path, auto&&... arguments) noexcept
	{
		std::string text;
		parse<JSON>::op<Options>(text, arguments...);
		path = base::PathFromUtf8(text);
	}
};

namespace modules
{

struct SettingsJsonOptions : glz::opts
{
	bool escape_control_characters = true;
	uint8_t indentation_width = 4;
};

template <class Settings>
std::string SettingsToJson(const Settings& settings)
{
	std::string json;
	// Can only fail for types that Glaze doesn't know, and those don't compile
	static_cast<void>(glz::write<SettingsJsonOptions{}>(settings, json));
	return json;
}

// For a file that people read and edit. Settings that hold the JSON of others as text are indented only as a whole.
template <class Settings>
std::string SettingsToFileJson(const Settings& settings)
{
	return glz::prettify_json<SettingsJsonOptions{}>(SettingsToJson(settings)) + '\n';
}

// What is missing in the JSON gets its default value, and what is unknown is ignored
template <class Settings>
std::expected<Settings, std::string> SettingsFromJson(std::string_view json)
{
	constexpr SettingsJsonOptions kOptions = {{.null_terminated = false, .error_on_unknown_keys = false}};
	Settings settings;
	if (const glz::error_ctx error = glz::read<kOptions>(settings, json))
		return std::unexpected(glz::format_error(error, json));
	return settings;
}

// The JSON of others that settings hold as text comes back without the file's indentation
template <class Settings>
std::expected<Settings, std::string> SettingsFromFileJson(std::string json)
{
	// Minifying doesn't check the structure: it would make one number of [1 2]
	if (!glz::validate_json(json))
		json = glz::minify_json(json);
	return SettingsFromJson<Settings>(json);
}

} // namespace modules
