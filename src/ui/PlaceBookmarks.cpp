// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "ui/PlaceBookmarks.hpp"

#include "modules/panels/RecordingText.hpp"

#include <algorithm>
#include <optional>

namespace ui
{

// Sizes from the plate HybridPlayer
constexpr BookmarkListLayout kPlaceBookmarkLayout = {
	.title = "BOOKMARKS",
	.hint = "Click to jump · double-click to rename",
	.width = 300,
	.columns = {.key = 52},
};

PlaceBookmarks::PlaceBookmarks(engine::Receiver& receiver, engine::BookmarkStore& store)
	: _receiver(receiver), _store(store), _popover("place bookmarks", kPlaceBookmarkLayout)
{
}

void PlaceBookmarks::Render(const ImRect& popoverArea)
{
	if (const std::filesystem::path& file = _receiver.Source().AsFileSource()->File(); file != _recording)
	{
		// A name that is typed while another file opens still belongs to the last one
		if (const std::optional<bevel::EditableListAction> action = _popover.LeaveList())
			Handle(*action);
		_recording = file;
	}
	const modules::ITransport* const transport = _receiver.Source().Transport();
	const double length = transport != nullptr ? transport->Duration() : 0;
	if (_popover.RenderKeys(length > 0) && length > 0)
	{
		const double position = std::clamp(transport->Position() / length, 0.0, 1.0);
		_popover.EditAdded(_store.Add(_recording, {position, _receiver.Selected().ProposeBookmarkName()}));
	}

	std::vector<bevel::EditableRow> rows;
	for (const engine::PlaceBookmark& place : _store.Places(_recording))
		rows.push_back({.name = place.name, .key = modules::RecordingTimeText(place.position * length),
			.enabled = length > 0});
	if (const std::optional<bevel::EditableListAction> action =
			_popover.RenderList(popoverArea, bevel::PopoverEdge::Bottom, rows))
		Handle(*action);
}

void PlaceBookmarks::Handle(const bevel::EditableListAction& action)
{
	using Kind = bevel::EditableListAction::Kind;
	switch (action.kind)
	{
	case Kind::Click:
		if (modules::ITransport* const transport = _receiver.Source().Transport())
			transport->Seek(_store.Places(_recording).at(action.row).position * transport->Duration());
		break;
	case Kind::Rename: _store.RenamePlace(_recording, action.row, action.name); break;
	case Kind::Remove: _store.RemovePlace(_recording, action.row); break;
	}
}

std::vector<double> PlaceBookmarks::Times() const
{
	const modules::ITransport* const transport = _receiver.Source().Transport();
	const modules::IFileSource* const files = _receiver.Source().AsFileSource();
	if (transport == nullptr || files == nullptr)
		return {};
	std::vector<double> times;
	for (const engine::PlaceBookmark& place : _store.Places(files->File()))
		times.push_back(place.position * transport->Duration());
	return times;
}

} // namespace ui
