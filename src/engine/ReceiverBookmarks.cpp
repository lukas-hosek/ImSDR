// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "engine/Receiver.hpp"

#include <algorithm>
#include <format>
#include <ranges>

namespace engine
{

std::optional<Bookmark> Receiver::ProposeBookmark() const
{
	using Kind = Bookmark::Kind;
	Bookmark bookmark{.name = _selected->ProposeBookmarkName()};
	const modules::ITunable* const tunable = _selected->AsTunable();
	if (tunable == nullptr)
	{
		// The source, or the recorder while it records the whole span
		if (!HasSpan())
			return std::nullopt;
		bookmark.description = "Baseband";
		bookmark.band.center = CenterFrequency();
		return bookmark;
	}
	bookmark.band = tunable->GetBand();
	bookmark.state = _selected->SaveBookmarkState();
	if (_selected == &_recorder)
	{
		bookmark.kind = Kind::Slice;
		bookmark.description = std::format("IQ slice · {}", modules::SliceWidthName(_recorder.Settings().sliceWidth));
		return bookmark;
	}
	bookmark.kind = Kind::Demodulator;
	bookmark.demodulatorType = _selected->TypeId();
	if (const modules::DemodulatorType* const type = FindDemodulatorType(bookmark.demodulatorType))
	{
		bookmark.description = type->name;
		// A kind that has no modes is called the same
		if (const std::string label = tunable->ShortLabel(); label != type->name)
			bookmark.description += std::format(" · {}", label);
	}
	return bookmark;
}

BookmarkObstacle Receiver::ObstacleTo(const Bookmark& bookmark) const
{
	using Kind = Bookmark::Kind;
	if (bookmark.kind == Kind::Demodulator && FindDemodulatorType(bookmark.demodulatorType) == nullptr)
		return BookmarkObstacle::UnknownType;
	if (!HasSpan())
		return BookmarkObstacle::NoFile;
	const bool isLocked = !LockHolder().empty();
	// It tunes the SDR and nothing else. So with a span that can't move it is of no use, even at the same frequency.
	if (bookmark.kind == Kind::Baseband && !IsSdr())
		return BookmarkObstacle::FileCannotTune;
	// There is only one SDR and one recorder, so there is never another one that could take it
	if (bookmark.kind != Kind::Demodulator && isLocked)
		return BookmarkObstacle::SdrLocked;
	// The one that it would go to may be what holds the lock
	if (bookmark.kind == Kind::Demodulator)
	{
		modules::IDemodulator* const used = LastUsedDemodulator(bookmark.demodulatorType);
		const modules::ITunable* const tunable = used != nullptr ? used->AsTunable() : nullptr;
		if (tunable != nullptr && !tunable->CanTune())
			return BookmarkObstacle::SdrLocked;
	}

	modules::Band band = bookmark.band.Needed();
	if (bookmark.kind == Kind::Baseband)
	{
		band.highEdge = _source->SampleRate() / 2;
		band.lowEdge = -band.highEdge;
	}
	// Hz, as both ends of the range are rounded
	constexpr double kTolerance = 1;
	const modules::FrequencyRange range = _source->GetTunableRange();
	if (band.Lowest() >= range.lowest - kTolerance && band.Highest() <= range.highest + kTolerance)
		return BookmarkObstacle::None;
	if (!IsSdr())
		return BookmarkObstacle::OutsideFile;
	return isLocked ? BookmarkObstacle::OutsideLockedSpan : BookmarkObstacle::OutOfRange;
}

void Receiver::Apply(const Bookmark& bookmark)
{
	UpdateLock();
	if (_isClosing || ObstacleTo(bookmark) != BookmarkObstacle::None)
		return;
	switch (bookmark.kind)
	{
	case Bookmark::Kind::Baseband:
		TuneSdr(bookmark.band.center);
		break;
	case Bookmark::Kind::Slice:
		ApplyTo(_recorder, bookmark, _recorder.AsTunable() != nullptr);
		break;
	case Bookmark::Kind::Demodulator:
		if (modules::IDemodulator* const used = LastUsedDemodulator(bookmark.demodulatorType))
			ApplyTo(*used, bookmark, true);
		else if (modules::IDemodulator* const added = CreateNewDemodulator(bookmark.demodulatorType))
		{
			ApplyTo(*added, bookmark, false);
			// Now, so that nothing is heard of its default settings
			added->SetInput(&_source->DspStream());
		}
		break;
	}
}

void Receiver::ApplyTo(modules::IModule& module, const Bookmark& bookmark, bool wasInSpectrum)
{
	// It can only fail if the file with the bookmarks is damaged. The frequency is still worth something then.
	static_cast<void>(module.LoadState(bookmark.state, modules::StateUse::Bookmark));
	// After the state, which says how wide the band is
	if (modules::ITunable* const tunable = module.AsTunable())
	{
		if (wasInSpectrum)
			TuneBandWithSdr(*tunable, bookmark.band.center);
		else
			TuneBand(*tunable, bookmark.band.center);
	}
	MakeSelected(module);
}

modules::IDemodulator* Receiver::LastUsedDemodulator(std::string_view typeId) const
{
	const auto latestFirst = std::views::reverse(_demodulatorsByUse);
	const auto found = std::ranges::find(latestFirst, typeId, &modules::IDemodulator::TypeId);
	return found != latestFirst.end() ? *found : nullptr;
}

} // namespace engine
