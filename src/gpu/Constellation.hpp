// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "gpu/Buffer.hpp"
#include "gpu/CommandRing.hpp"
#include "gpu/ComputePipeline.hpp"
#include "gpu/Image.hpp"

#include <array>
#include <complex>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace gpu
{

// How to draw a constellation. Colours are stored as ImGui's are: red is the lowest byte.
struct ConstellationView
{
	uint32_t size = 0; // pixels: it is a square, with 0 in the middle
	float reach = 0; // the value of the real or the imaginary part at its edges
	float dotSize = 0; // pixels: a dot is a square too
	std::array<float, 4> opacities{}; // of the dots of each batch, beginning with the latest
	uint32_t color = 0; // the picture is transparent where no dots are

	bool operator==(const ConstellationView&) const = default;
};

// The latest symbols of a digital signal, each drawn as a dot, with the real part to the right and the imaginary part
// upwards. It keeps them in the GPU's memory, so all can be drawn again in another size or colour.
class Constellation final
{
public:
	explicit Constellation(const Device& device);
	Constellation(const Constellation&) = delete;
	Constellation& operator=(const Constellation&) = delete;

	static constexpr size_t kBatches = std::tuple_size_v<decltype(ConstellationView::opacities)>;
	static constexpr size_t kMostSymbols = 4096;

	// Symbols that were received together, kMostSymbols at most. The oldest batch goes.
	void AddBatch(std::span<const std::complex<int16_t>> symbols);
	void Clear();

	// Draws into the top left corner of image, which must be large enough
	void Draw(const ConstellationView& view, const Image& image);
	// Changes whenever the same view would give another picture
	[[nodiscard]] uint64_t Version() const noexcept { return _version; }

private:
	struct Batch
	{
		uint32_t size = 0;
		uint64_t drawnUntil = 0; // submissions: once the GPU has finished so many, nothing reads it
	};

	// More than are drawn, so that the GPU has usually finished with the one that is overwritten
	static constexpr uint64_t kKeptBatches = 2 * kBatches;

	const Device& _device;
	ComputePipeline _addDots;
	ComputePipeline _drawDots;

	Buffer _symbols; // kMostSymbols for each batch
	std::optional<Buffer> _pixels; // of the last picture
	uint32_t _pixelsSize = 0; // of a square

	std::array<Batch, kKeptBatches> _batches; // number n is at n % kKeptBatches
	uint64_t _batchCount = 0; // ever added
	uint64_t _firstBatch = 0; // since the last Clear()
	uint64_t _version = 0;

	CommandRing _commands; // last, because the GPU has to finish before the buffers go
};

} // namespace gpu
