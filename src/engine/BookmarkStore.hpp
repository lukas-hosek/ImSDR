// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "engine/Bookmark.hpp"

#include <cstddef>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace engine
{

// A place in a recording that the player plays
struct PlaceBookmark
{
	double position = 0; // from 0 to 1, so that it stays right if the sample rate of the file is corrected
	std::string name;
};

// All bookmarks of the user: signals for the spectrum, and places in recordings. They have a file of their own, which
// is written with every change, so that neither a crash nor a damaged session loses them.
class BookmarkStore final
{
public:
	explicit BookmarkStore(std::filesystem::path path) : _path(std::move(path)) {}

	// Without a file there are no bookmarks. Those that can't be read are left out, and the result says why: the next
	// change would lose them for good.
	std::vector<std::string> Load();

	// In the order in which they were added
	const std::vector<Bookmark>& Signals() const { return _signals; }
	size_t Add(Bookmark signal); // returns its index, like the others below
	void RenameSignal(size_t index, std::string name);
	void RemoveSignal(size_t index);

	// In the order of the recording
	const std::vector<PlaceBookmark>& Places(const std::filesystem::path& recording) const;
	size_t Add(const std::filesystem::path& recording, PlaceBookmark place);
	void RenamePlace(const std::filesystem::path& recording, size_t index, std::string name);
	void RemovePlace(const std::filesystem::path& recording, size_t index);

	const std::filesystem::path& Path() const { return _path; }
	// Why the last change couldn't be saved. Empty if it is.
	const std::string& SaveError() const { return _saveError; }

private:
	void Save();

	const std::filesystem::path _path;
	std::vector<Bookmark> _signals;
	std::map<std::filesystem::path, std::vector<PlaceBookmark>> _places; // none is empty
	std::string _saveError;
};

} // namespace engine
