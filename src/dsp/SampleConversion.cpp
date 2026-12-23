// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/SampleConversion.hpp"

#include "base/Simd.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <cstdint>
#include <type_traits>

namespace dsp
{

// A file with floats can contain anything. Some of the radio's filters would never get rid of an infinite value.
constexpr float kHighestValue = 1e6f;

template <bool SwapIq, class Component>
static void ConvertComponents(const Component* source, float scale, float offset,
	std::span<std::complex<float>> samples)
{
	const base::Float8 scales(scale);
	const base::Float8 offsets(offset);
	const auto convert = [&](const Component* from, std::complex<float>* to)
	{
		base::Float8 value = MultiplyAdd(base::Float8::Load(from), scales, offsets);
		if constexpr (std::is_floating_point_v<Component>)
			value = DropBeyond(value, base::Float8(kHighestValue));
		(SwapIq ? SwapRealImaginary(value) : value).Store(to);
	};

	size_t i = 0;
	for (; i + base::Float8::kComplexSize <= samples.size(); i += base::Float8::kComplexSize)
		convert(source + 2 * i, &samples[i]);

	// The rest goes through arrays, so that nothing is read or written behind the end
	const size_t rest = samples.size() - i;
	std::array<Component, base::Float8::kSize> lastSource = {};
	std::array<std::complex<float>, base::Float8::kComplexSize> lastSamples;
	std::copy_n(source + 2 * i, 2 * rest, lastSource.begin());
	convert(lastSource.data(), lastSamples.data());
	std::copy_n(lastSamples.begin(), rest, samples.begin() + static_cast<std::ptrdiff_t>(i));
}

template <bool SwapIq>
static void ConvertFormat(std::span<const std::byte> bytes, SampleFormat format, std::span<std::complex<float>> samples)
{
	const void* const source = bytes.data();
	switch (format)
	{
	case SampleFormat::Ci8:
		ConvertComponents<SwapIq>(static_cast<const int8_t*>(source), 1 / 128.0f, 0, samples);
		break;
	case SampleFormat::Cu8:
		// Zero lies halfway between 127 and 128
		ConvertComponents<SwapIq>(static_cast<const uint8_t*>(source), 1 / 128.0f, -127.5f / 128, samples);
		break;
	case SampleFormat::Ci16:
		ConvertComponents<SwapIq>(static_cast<const int16_t*>(source), 1 / 32768.0f, 0, samples);
		break;
	case SampleFormat::Cf32: ConvertComponents<SwapIq>(static_cast<const float*>(source), 1, 0, samples); break;
	}
}

void ConvertToFloat(std::span<const std::byte> bytes, SampleFormat format, bool swapIq,
	std::span<std::complex<float>> samples)
{
	assert(bytes.size() == samples.size() * static_cast<size_t>(BytesPerSample(format)));
	if (swapIq)
		ConvertFormat<true>(bytes, format, samples);
	else
		ConvertFormat<false>(bytes, format, samples);
}

void ConvertToCi16(std::span<const std::complex<float>> samples, float fullScale, std::span<int16_t> components)
{
	assert(components.size() == 2 * samples.size());
	const base::Float8 scale(fullScale);
	size_t i = 0;
	for (; i + base::Float8::kComplexSize <= samples.size(); i += base::Float8::kComplexSize)
		(base::Float8::Load(&samples[i]) * scale).Store(&components[2 * i]);

	// The rest goes through arrays, so that nothing is read or written behind the end
	const size_t rest = samples.size() - i;
	std::array<std::complex<float>, base::Float8::kComplexSize> lastSamples = {};
	std::array<int16_t, base::Float8::kSize> lastComponents;
	std::copy_n(samples.begin() + static_cast<std::ptrdiff_t>(i), rest, lastSamples.begin());
	(base::Float8::Load(lastSamples.data()) * scale).Store(lastComponents.data());
	std::copy_n(lastComponents.begin(), 2 * rest, components.begin() + static_cast<std::ptrdiff_t>(2 * i));
}

SignalLevel UnpackRealSamples(std::span<const std::byte> bytes, std::span<int16_t> samples)
{
	using base::Shorts16;
	assert(samples.size() % Shorts16::kSize == 0 && 2 * bytes.size() == 3 * samples.size());
	constexpr int16_t kFullScale = 2048;
	// So many that the sum of their squares fits into 32 bits
	constexpr size_t kPieceLength = 2048;
	const Shorts16 middle(kFullScale); // the samples have no sign
	int64_t power = 0;
	Shorts16 peaks;
	for (size_t start = 0; start < samples.size(); start += kPieceLength)
	{
		const size_t end = std::min(start + kPieceLength, samples.size());
		base::Ints8 powers;
		for (size_t i = start; i < end; i += Shorts16::kSize)
		{
			const Shorts16 values = Shorts16::LoadPacked12(&bytes[i / 2 * 3]) - middle;
			powers += MultiplyAddPairs(values, values);
			peaks = Max(peaks, Abs(values));
			values.ShiftUp(4).Store(&samples[i]);
		}
		power += powers.Sum();
	}
	// A real carrier has only half the power of a complex one
	const double average = samples.empty() ? 0 : 2 * static_cast<double>(power) / static_cast<double>(samples.size());
	return {.power = static_cast<float>(average / (double{kFullScale} * kFullScale)),
		.peak = static_cast<float>(peaks.HighestElement()) / kFullScale};
}

template <size_t FieldBytes>
static void SwapFields(std::span<const std::byte> bytes, std::span<std::byte> swapped)
{
	size_t i = 0;
	for (; i + base::Bytes32::kSize <= bytes.size(); i += base::Bytes32::kSize)
		base::Bytes32::Load(&bytes[i]).SwapNeighbours<FieldBytes>().Store(&swapped[i]);

	// The rest goes through an array, so that nothing is read or written behind the end
	const size_t rest = bytes.size() - i;
	std::array<std::byte, base::Bytes32::kSize> last = {};
	std::copy_n(bytes.begin() + static_cast<std::ptrdiff_t>(i), rest, last.begin());
	base::Bytes32::Load(last.data()).SwapNeighbours<FieldBytes>().Store(last.data());
	std::copy_n(last.begin(), rest, swapped.begin() + static_cast<std::ptrdiff_t>(i));
}

void SwapIq(std::span<const std::byte> bytes, SampleFormat format, std::span<std::byte> swapped)
{
	assert(swapped.size() == bytes.size() && bytes.size() % static_cast<size_t>(BytesPerSample(format)) == 0);
	switch (format)
	{
	case SampleFormat::Ci8:
	case SampleFormat::Cu8: SwapFields<1>(bytes, swapped); break;
	case SampleFormat::Ci16: SwapFields<2>(bytes, swapped); break;
	case SampleFormat::Cf32: SwapFields<4>(bytes, swapped); break;
	}
}

} // namespace dsp
