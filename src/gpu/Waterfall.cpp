// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "gpu/Waterfall.hpp"

#include <algorithm>
#include <cassert>
#include <limits>

namespace gpu
{

// Compiled from shaders/ by the build
constexpr uint32_t kAddToRowShader[] =
#include "shaders/AddToRow.comp.inc"
	;
constexpr uint32_t kDrawWaterfallShader[] =
#include "shaders/DrawWaterfall.comp.inc"
	;

// The same layout as in the shaders
struct AddToRowConstants
{
	VkDeviceAddress line;
	VkDeviceAddress row;
	float lowestDb;
	float stepsPerDb;
	uint32_t isFirst;
	uint32_t size;
};

struct DrawWaterfallConstants
{
	VkDeviceAddress rows;
	VkDeviceAddress colors;
	VkDeviceAddress pixels;
	uint32_t width;
	uint32_t background;
	float lowestLevel;
	float colorsPerLevel;
};

struct DrawnRow
{
	VkDeviceAddress levels;
	float firstBin;
	float binsPerPixel;
	uint32_t size;
	uint32_t place;
};

// 16 bits hold levels from -200 to 56 dB in steps that are much finer than the colours
constexpr float kLowestDb = -200;
constexpr float kStepsPerDb = 256;
// A row has a level for each bin, and one for each group of 16 bins
constexpr uint32_t kBinsPerWord = 2;
constexpr uint32_t kBinsPerGroupWord = 32;
// 2048 rows of 65536 bins, more than a 4K screen can show
constexpr VkDeviceSize kLevelsBytes = VkDeviceSize{272} << 20;
constexpr uint64_t kLevelsWords = kLevelsBytes / sizeof(uint32_t);
constexpr uint32_t kSubmissions = 8;
// For a line, or for the table of rows with the colours behind it
constexpr VkDeviceSize kRowTableBytes = Waterfall::kMaxHeight * sizeof(DrawnRow);
constexpr VkDeviceSize kUploadBytes =
	std::max<VkDeviceSize>(SpectrumAnalyzer::kMaxSize * sizeof(float), kRowTableBytes + 256 * sizeof(uint32_t));

Waterfall::Waterfall(const Device& device)
	: _device(device), _addToRow(device, kAddToRowShader, sizeof(AddToRowConstants)),
	  _drawWaterfall(device, kDrawWaterfallShader, sizeof(DrawWaterfallConstants)),
	  _levels(device, BufferUse::GpuOnly, kLevelsBytes),
	  _uploads(device, BufferUse::Upload, kSubmissions * kUploadBytes), _commands(device, kSubmissions)
{
}

VkDeviceAddress Waterfall::AddressOf(const Row& row) const
{
	return _levels.Address() + row.begin % kLevelsWords * sizeof(uint32_t);
}

VkDeviceSize Waterfall::UploadOffset() const { return _commands.Submitted() % kSubmissions * kUploadBytes; }

void Waterfall::SetLinesPerRow(int count)
{
	assert(count > 0);
	_linesPerRow = count;
}

void Waterfall::StartRow(const SpectrumLine& line)
{
	const uint32_t size = static_cast<uint32_t>(line.power.size());
	const uint64_t words = size / kBinsPerWord + size / kBinsPerGroupWord;
	// A row is in one piece. If it doesn't fit in front of the ring's end, that rest stays unused.
	const uint64_t untilWrap = kLevelsWords - _end % kLevelsWords;
	const uint64_t begin = words <= untilWrap ? _end : _end + untilWrap;
	_rows.push_back({.begin = begin, .size = size, .range = line.range});
	_end = begin + words;
	while (_rows.size() > kMaxRows || _rows.front().begin + kLevelsWords < _end)
		_rows.pop_front();
	_linesInRow = 0;
	++_rowsStarted;
}

void Waterfall::AddLine(const SpectrumLine& line)
{
	const bool continuesRow = !_rows.empty() && _linesInRow < _linesPerRow && _rows.back().range == line.range &&
		_rows.back().size == line.power.size();
	if (!continuesRow)
		StartRow(line);

	// Waits for the slot, so it comes before the upload
	const VkCommandBuffer commands = _commands.Begin();
	const VkDeviceSize upload = UploadOffset();
	const std::span<float> target = _uploads.Items<float>().subspan(upload / sizeof(float), line.power.size());
	std::ranges::copy(line.power, target.begin());

	// The submission before may have drawn this part of the ring, or written the same row
	AddComputeBarrier(commands);
	const AddToRowConstants constants{
		.line = _uploads.Address() + upload,
		.row = AddressOf(_rows.back()),
		.lowestDb = kLowestDb,
		.stepsPerDb = kStepsPerDb,
		.isFirst = _linesInRow == 0 ? 1u : 0u,
		.size = _rows.back().size,
	};
	_addToRow.Run(commands, constants, _rows.back().size / kBinsPerGroupWord);
	_commands.Submit();
	++_linesInRow;
	_rows.back().version = ++_version;
}

void Waterfall::Clear()
{
	_rows.clear();
	++_version;
}

void Waterfall::SetFrequencyOffset(double hz)
{
	if (hz == _frequencyOffset)
		return;
	_frequencyOffset = hz;
	_drawnVersions.clear();
	++_version;
}

void Waterfall::Draw(const WaterfallView& view, const Image& image)
{
	assert(view.width > 0 && view.height > 0 && view.height <= kMaxHeight && view.width <= image.Extent().width &&
		view.height <= image.Extent().height);
	assert(view.highestFrequency > view.lowestFrequency && view.maxDb > view.minDb);
	const VkDeviceSize pixelsBytes = VkDeviceSize{view.width} * view.height * sizeof(uint32_t);
	if (pixelsBytes > _pixelsBytes)
	{
		_commands.WaitForAll();
		_pixelsBytes = VkDeviceSize{image.Extent().width} * image.Extent().height * sizeof(uint32_t);
		_pixels.emplace(_device, BufferUse::GpuOnly, _pixelsBytes);
		_drawnVersions.clear();
	}
	if (view != _drawnView || _drawnVersions.empty())
	{
		_drawnView = view;
		constexpr uint64_t kNothingDrawn = std::numeric_limits<uint64_t>::max();
		_drawnVersions.assign(view.height, kNothingDrawn);
	}
	// The rows that are already there move down
	const uint64_t newRows = _rowsStarted - _rowsDrawn;
	_topRow = (_topRow + view.height - static_cast<uint32_t>(newRows % view.height)) % view.height;
	_rowsDrawn = _rowsStarted;

	const VkCommandBuffer commands = _commands.Begin();
	const VkDeviceSize upload = UploadOffset();
	const std::span<DrawnRow> table{
		reinterpret_cast<DrawnRow*>(_uploads.Items<std::byte>().data() + upload), kMaxHeight};
	uint32_t changedRows = 0;
	for (uint32_t index = 0; index < view.height; ++index)
	{
		const uint32_t place = (_topRow + index) % view.height;
		const Row row = index < _rows.size() ? _rows[_rows.size() - 1 - index] : Row();
		if (_drawnVersions[place] == row.version)
			continue;
		_drawnVersions[place] = row.version;
		DrawnRow& drawn = table[changedRows++];
		drawn = {.place = place};
		if (row.size == 0)
			continue;
		const double binWidth = row.range.sampleRate / row.size;
		// A bin lies around its frequency, and the centre has bin size / 2
		const double centerFrequency = row.range.centerFrequency + _frequencyOffset;
		const double firstBin = (view.lowestFrequency - centerFrequency) / binWidth + row.size / 2 + 0.5;
		drawn = {
			.levels = AddressOf(row),
			// After a large retune it can be too far away for the shader's integers
			.firstBin = static_cast<float>(std::clamp(firstBin, -1e9, 1e9)),
			.binsPerPixel =
				static_cast<float>((view.highestFrequency - view.lowestFrequency) / view.width / binWidth),
			.size = row.size,
			.place = place,
		};
	}
	const size_t colorsOffset = (upload + kRowTableBytes) / sizeof(uint32_t);
	std::ranges::copy(view.colors, _uploads.Items<uint32_t>().subspan(colorsOffset).begin());

	AddComputeBarrier(commands);
	const DrawWaterfallConstants constants{
		.rows = _uploads.Address() + upload,
		.colors = _uploads.Address() + upload + kRowTableBytes,
		.pixels = _pixels->Address(),
		.width = view.width,
		.background = view.background,
		.lowestLevel = (view.minDb - kLowestDb) * kStepsPerDb,
		.colorsPerLevel = static_cast<float>(view.colors.size() - 1) / ((view.maxDb - view.minDb) * kStepsPerDb),
	};
	_drawWaterfall.Run(commands, constants, view.width, changedRows);
	image.RecordCopy(commands, *_pixels, {view.width, view.height}, _topRow);
	_commands.Submit();
}

} // namespace gpu
