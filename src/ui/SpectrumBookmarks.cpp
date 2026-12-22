// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "ui/SpectrumBookmarks.hpp"

#include "modules/panels/RecordingText.hpp"

#include <format>
#include <optional>
#include <string>
#include <utility>

namespace ui
{

// Sizes from the plate HybridBookmarks
constexpr BookmarkListLayout kSpectrumBookmarkLayout = {
	.title = "SPECTRUM BOOKMARKS",
	.hint = "Click to tune · double-click to rename",
	.width = 440,
	.columns = {.value = 92, .note = 112},
};

// Why a bookmark is greyed out, or nothing
static std::string ObstacleText(engine::BookmarkObstacle obstacle, const std::string& lockHolder)
{
	using Obstacle = engine::BookmarkObstacle;
	switch (obstacle)
	{
	case Obstacle::None: break;
	case Obstacle::UnknownType: return "This version of ImSDR has nothing that receives it";
	case Obstacle::NoFile: return "No file is open";
	case Obstacle::FileCannotTune: return "A file can't be retuned";
	case Obstacle::SdrLocked: return modules::LockText(lockHolder);
	case Obstacle::OutsideFile: return "Outside the span of this file";
	case Obstacle::OutsideLockedSpan:
		return std::format("Outside the span, and the SDR is locked while {} records", lockHolder);
	case Obstacle::OutOfRange: return "Out of range for this SDR and converter";
	}
	return {};
}

// "98.700"
static std::string BookmarkFrequencyText(const engine::Bookmark& bookmark)
{
	return std::format("{:.3f}", bookmark.band.center / 1e6);
}

SpectrumBookmarks::SpectrumBookmarks(engine::Receiver& receiver, engine::BookmarkStore& store)
	: _receiver(receiver), _store(store), _popover("spectrum bookmarks", kSpectrumBookmarkLayout)
{
}

void SpectrumBookmarks::Render(const ImRect& popoverArea)
{
	std::optional<engine::Bookmark> proposal = _receiver.ProposeBookmark();
	if (_popover.RenderKeys(proposal.has_value()) && proposal)
		_popover.EditAdded(_store.Add(std::move(*proposal)));
	const std::optional<bevel::EditableListAction> action =
		_popover.RenderList(popoverArea, bevel::PopoverEdge::Top, Rows());
	if (!action)
		return;
	using Kind = bevel::EditableListAction::Kind;
	switch (action->kind)
	{
	case Kind::Click: Apply(action->row); break;
	case Kind::Rename: _store.RenameSignal(action->row, action->name); break;
	case Kind::Remove: _store.RemoveSignal(action->row); break;
	}
}

std::vector<bevel::EditableRow> SpectrumBookmarks::Rows() const
{
	const std::string lockHolder = _receiver.LockHolder();
	std::vector<bevel::EditableRow> rows;
	for (const engine::Bookmark& bookmark : _store.Signals())
	{
		const engine::BookmarkObstacle obstacle = _receiver.ObstacleTo(bookmark);
		rows.push_back({
			.name = bookmark.name,
			.value = BookmarkFrequencyText(bookmark),
			.note = bookmark.description,
			.enabled = obstacle == engine::BookmarkObstacle::None,
			.tooltip = ObstacleText(obstacle, lockHolder),
		});
	}
	return rows;
}

std::vector<BookmarkTag> SpectrumBookmarks::Tags() const
{
	const std::string lockHolder = _receiver.LockHolder();
	std::vector<BookmarkTag> tags;
	for (const engine::Bookmark& bookmark : _store.Signals())
	{
		const engine::BookmarkObstacle obstacle = _receiver.ObstacleTo(bookmark);
		std::string tooltip =
			std::format("{} · {} · {}", bookmark.name, BookmarkFrequencyText(bookmark), bookmark.description);
		const std::string reason = ObstacleText(obstacle, lockHolder);
		if (!reason.empty())
			tooltip += "\n" + reason;
		tags.push_back({
			.frequency = bookmark.band.center,
			.name = bookmark.name,
			.tooltip = std::move(tooltip),
			.isEnabled = reason.empty(),
		});
	}
	return tags;
}

void SpectrumBookmarks::Apply(size_t index)
{
	_receiver.Apply(_store.Signals().at(index));
	_popover.Mark(index);
}

} // namespace ui
