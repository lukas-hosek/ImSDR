// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/SlidingMinimum.hpp"

#include "base/Simd.hpp"

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <limits>

namespace dsp
{

SlidingMinimum::SlidingMinimum(size_t size, size_t partUpdates, size_t partCount)
	: _size(size), _partUpdates(std::max<size_t>(1, partUpdates)), _partCount(partCount), _current(size),
	  _parts(size * partCount), _minimum(size)
{
	assert(size % base::Float8::kSize == 0);
	Reset();
}

void SlidingMinimum::Reset()
{
	std::ranges::fill(_current, std::numeric_limits<float>::infinity());
	std::ranges::fill(_parts, std::numeric_limits<float>::infinity());
	std::ranges::fill(_minimum, std::numeric_limits<float>::infinity());
	_updatesInPart = 0;
	_oldestPart = 0;
}

void SlidingMinimum::Update(std::span<const float> values)
{
	for (size_t k = 0; k < _size; k += base::Float8::kSize)
	{
		base::Float8 minimum = Min(base::Float8::Load(&values[k]), base::Float8::Load(&_current[k]));
		minimum.Store(&_current[k]);
		for (size_t part = 0; part < _partCount; ++part)
			minimum = Min(minimum, base::Float8::Load(&_parts[part * _size + k]));
		minimum.Store(&_minimum[k]);
	}
	if (++_updatesInPart < _partUpdates)
		return;
	// The finished part takes the place of the oldest one
	std::ranges::copy(_current, _parts.begin() + static_cast<std::ptrdiff_t>(_oldestPart * _size));
	_oldestPart = (_oldestPart + 1) % _partCount;
	std::ranges::fill(_current, std::numeric_limits<float>::infinity());
	_updatesInPart = 0;
}

} // namespace dsp
