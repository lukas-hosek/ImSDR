// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "gpu/Buffer.hpp"
#include "gpu/CommandRing.hpp"
#include "gpu/ComputePipeline.hpp"
#include "gpu/Image.hpp"
#include "gpu/SpectrumAnalyzer.hpp"

#include <array>
#include <cstdint>
#include <deque>
#include <optional>
#include <vector>

namespace gpu
{

// Which part of the waterfall's history to draw, and how. Colours are stored as ImGui's are: red is the lowest byte.
struct WaterfallView
{
	uint32_t width = 0; // pixels
	uint32_t height = 0; // pixels: one for each row, and at most Waterfall::kMaxHeight
	double lowestFrequency = 0; // Hz, at the left edge
	double highestFrequency = 0; // Hz, at the right edge
	float minDb = -120;
	float maxDb = -20;
	std::array<uint32_t, 256> colors{}; // from minDb to maxDb
	uint32_t background = 0; // where there is no signal

	bool operator==(const WaterfallView&) const = default;
};

// The history of the spectrum, in the GPU's memory. Every row keeps the levels and the range of frequencies that it was
// received with, so all of it can be drawn again after a retune, or with other levels and colours.
class Waterfall final
{
public:
	explicit Waterfall(const Device& device);
	Waterfall(const Waterfall&) = delete;
	Waterfall& operator=(const Waterfall&) = delete;

	// A row is the strongest of this many lines
	void SetLinesPerRow(int count);
	void AddLine(const SpectrumLine& line);
	void Clear();
	// Added to the frequencies of all rows, including those that are already there
	void SetFrequencyOffset(double hz);

	// Draws into the top left corner of image, which must be large enough, with the newest row on top
	void Draw(const WaterfallView& view, const Image& image);
	// Changes whenever the same view would give another picture
	[[nodiscard]] uint64_t Version() const noexcept { return _version; }

	static constexpr uint32_t kMaxRows = 4096; // of the history
	static constexpr uint32_t kMaxHeight = 16384; // of a view, which may be higher than the history

private:
	struct Row
	{
		uint64_t begin = 0; // in all the words ever written
		uint32_t size = 0; // bins
		SpectrumRange range;
		uint64_t version = 0; // of the waterfall, when the last line was added
	};

	void StartRow(const SpectrumLine& line);
	[[nodiscard]] VkDeviceAddress AddressOf(const Row& row) const;
	// The part of _uploads that belongs to the submission that comes next
	[[nodiscard]] VkDeviceSize UploadOffset() const;

	const Device& _device;
	ComputePipeline _addToRow;
	ComputePipeline _drawWaterfall;

	Buffer _levels; // a ring of rows
	Buffer _uploads; // one part for each submission
	// The last picture, a ring of rows, so that a new line needs only one row drawn
	std::optional<Buffer> _pixels;
	VkDeviceSize _pixelsBytes = 0;
	WaterfallView _drawnView;
	std::vector<uint64_t> _drawnVersions; // of the row of the history in each row of pixels, 0 without one
	uint32_t _topRow = 0; // of the picture, in the ring
	uint64_t _rowsStarted = 0;
	uint64_t _rowsDrawn = 0; // how many had started by the last picture

	std::deque<Row> _rows; // the newest is the last
	uint64_t _end = 0; // of the newest row
	double _frequencyOffset = 0;
	int _linesPerRow = 1;
	int _linesInRow = 0;
	uint64_t _version = 0;

	CommandRing _commands; // last, because the GPU has to finish before the buffers go
};

} // namespace gpu
