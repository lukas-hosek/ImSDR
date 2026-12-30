// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "engine/BookmarkStore.hpp"

#include "engine/SavedFrequency.hpp"
#include "io/TextFile.hpp"
#include "modules/SettingsJson.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <optional>
#include <system_error>
#include <utility>

template <>
struct glz::meta<engine::Bookmark::Kind>
{
	using enum engine::Bookmark::Kind;
	static constexpr auto value = glz::enumerate("demodulator", Demodulator, "slice", Slice, "baseband", Baseband);
};

namespace engine
{

struct SavedSignal
{
	Bookmark::Kind kind = Bookmark::Kind::Baseband;
	std::string demodulatorType;
	std::string name;
	std::string description;
	double center = 0; // Hz, RF, and the edges as offsets from it
	double lowEdge = 0;
	double highEdge = 0;
	std::optional<double> neededReach; // none: all of the band
	std::optional<glz::raw_json> settings;
};

// Each bookmark stays a text, so that one that can't be read doesn't take the others with it
struct SavedPlaces
{
	std::filesystem::path recording;
	std::vector<glz::raw_json> bookmarks;
};

struct SavedBookmarks
{
	int version = 1;
	std::vector<glz::raw_json> signals;
	std::vector<glz::raw_json> places;
};

template <class Saved>
static std::optional<Saved> LoadSavedBookmark(const glz::raw_json& json, std::vector<std::string>& problems)
{
	std::expected<Saved, std::string> saved = modules::SettingsFromJson<Saved>(json.str);
	if (saved)
		return std::move(*saved);
	problems.push_back("A bookmark can't be read: " + saved.error());
	return std::nullopt;
}

// JSON has no infinity
static std::optional<double> SavedNeededReach(const modules::Band& band)
{
	return std::isfinite(band.neededReach) ? std::optional(band.neededReach) : std::nullopt;
}

static double LoadNeededReach(std::optional<double> saved)
{
	return saved ? std::abs(LimitSavedFrequency(*saved)) : modules::Band().neededReach;
}

std::vector<std::string> BookmarkStore::Load()
{
	std::error_code error;
	if (!std::filesystem::exists(_path, error) && !error)
		return {};
	const std::expected<SavedBookmarks, std::string> saved =
		io::ReadTextFile(_path, "The file with the bookmarks").and_then(modules::SettingsFromFileJson<SavedBookmarks>);
	if (!saved)
		return {std::format("The bookmarks can't be read: {}", saved.error())};

	std::vector<std::string> problems;
	for (const glz::raw_json& json : saved->signals)
	{
		if (std::optional<SavedSignal> signal = LoadSavedBookmark<SavedSignal>(json, problems))
		{
			_signals.push_back({
				.kind = signal->kind,
				.demodulatorType = std::move(signal->demodulatorType),
				.name = std::move(signal->name),
				.description = std::move(signal->description),
				.band = {
					.center = LimitSavedFrequency(signal->center),
					.lowEdge = LimitSavedFrequency(signal->lowEdge),
					.highEdge = LimitSavedFrequency(signal->highEdge),
					.neededReach = LoadNeededReach(signal->neededReach),
				},
				.state = signal->settings ? std::move(signal->settings->str) : std::string(),
			});
		}
	}
	for (const glz::raw_json& json : saved->places)
	{
		const std::optional<SavedPlaces> places = LoadSavedBookmark<SavedPlaces>(json, problems);
		if (!places)
			continue;
		std::vector<PlaceBookmark> loaded;
		for (const glz::raw_json& placeJson : places->bookmarks)
		{
			if (std::optional<PlaceBookmark> place = LoadSavedBookmark<PlaceBookmark>(placeJson, problems))
				loaded.push_back({std::clamp(place->position, 0.0, 1.0), std::move(place->name)});
		}
		std::ranges::stable_sort(loaded, {}, &PlaceBookmark::position);
		if (!loaded.empty())
			_places[places->recording] = std::move(loaded);
	}
	return problems;
}

void BookmarkStore::Save()
{
	SavedBookmarks saved;
	for (const Bookmark& signal : _signals)
	{
		std::optional<glz::raw_json> settings;
		if (!signal.state.empty())
			settings = glz::raw_json{signal.state};
		saved.signals.push_back({modules::SettingsToJson(SavedSignal{
			.kind = signal.kind,
			.demodulatorType = signal.demodulatorType,
			.name = signal.name,
			.description = signal.description,
			.center = signal.band.center,
			.lowEdge = signal.band.lowEdge,
			.highEdge = signal.band.highEdge,
			.neededReach = SavedNeededReach(signal.band),
			.settings = std::move(settings),
		})});
	}
	for (const auto& [recording, places] : _places)
	{
		SavedPlaces savedPlaces{.recording = recording};
		for (const PlaceBookmark& place : places)
			savedPlaces.bookmarks.push_back({modules::SettingsToJson(place)});
		saved.places.push_back({modules::SettingsToJson(savedPlaces)});
	}
	const std::expected<void, std::string> result = io::ReplaceOwnFile(_path, modules::SettingsToFileJson(saved));
	_saveError = result ? std::string() : result.error();
}

size_t BookmarkStore::Add(Bookmark signal)
{
	_signals.push_back(std::move(signal));
	Save();
	return _signals.size() - 1;
}

void BookmarkStore::RenameSignal(size_t index, std::string name)
{
	_signals.at(index).name = std::move(name);
	Save();
}

void BookmarkStore::RemoveSignal(size_t index)
{
	_signals.erase(_signals.begin() + static_cast<std::ptrdiff_t>(index));
	Save();
}

const std::vector<PlaceBookmark>& BookmarkStore::Places(const std::filesystem::path& recording) const
{
	static const std::vector<PlaceBookmark> kNone;
	const auto found = _places.find(recording);
	return found != _places.end() ? found->second : kNone;
}

size_t BookmarkStore::Add(const std::filesystem::path& recording, PlaceBookmark place)
{
	std::vector<PlaceBookmark>& places = _places[recording];
	const auto behind = std::ranges::upper_bound(places, place.position, {}, &PlaceBookmark::position);
	const auto added = places.insert(behind, std::move(place));
	Save();
	return static_cast<size_t>(added - places.begin());
}

void BookmarkStore::RenamePlace(const std::filesystem::path& recording, size_t index, std::string name)
{
	_places.at(recording).at(index).name = std::move(name);
	Save();
}

void BookmarkStore::RemovePlace(const std::filesystem::path& recording, size_t index)
{
	const auto found = _places.find(recording);
	if (found == _places.end())
		return;
	found->second.erase(found->second.begin() + static_cast<std::ptrdiff_t>(index));
	if (found->second.empty())
		_places.erase(found);
	Save();
}

} // namespace engine
