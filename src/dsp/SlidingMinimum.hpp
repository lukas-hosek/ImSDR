// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <cstddef>
#include <span>
#include <vector>

namespace dsp
{

// The minimum of each of several values, such as the power in each bin of a spectrum, over the last updates. It
// follows a value down at once, and up once the lower ones have left the window, also after silence.
class SlidingMinimum final
{
public:
	// size: a multiple of 8. The window is made of partCount parts of partUpdates updates each, and the one being
	// filled.
	SlidingMinimum(size_t size, size_t partUpdates, size_t partCount);

	void Update(std::span<const float> values);
	std::span<const float> Minimum() const { return _minimum; }
	void Reset();

private:
	size_t _size;
	size_t _partUpdates;
	size_t _partCount;
	size_t _updatesInPart = 0;
	size_t _oldestPart = 0;
	std::vector<float> _current; // of the part being filled
	std::vector<float> _parts; // the minimum of each finished part, one row each
	std::vector<float> _minimum;
};

} // namespace dsp
