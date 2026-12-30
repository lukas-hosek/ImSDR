// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "bitstream/CcsdsFrameDecoder.hpp"
#include "bitstream/ConvolutionalCode.hpp"
#include "bitstream/Randomizer.hpp"
#include "bitstream/ReedSolomon.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <numeric>
#include <optional>
#include <random>
#include <span>
#include <vector>

namespace test
{

// What a Metop satellite sends as AHRPT, with frames that are known
class AhrptSignal final
{
public:
	static constexpr size_t kFrameBytes = 1024;
	static constexpr double kSymbolRate = 7e6 / 3;
	static constexpr double kFrameRate = kSymbolRate * 1.5 / (8 * kFrameBytes);
	static constexpr double kLeadSymbols = 40; // of noise, before the first frame
	static constexpr float kNoiseLevel = 0.02f; // for the same power in every symbol's time at any sample rate

	using Frame = std::array<uint8_t, kFrameBytes>;

	explicit AhrptSignal(size_t frameCount, unsigned seed = 1) : _seed(seed)
	{
		std::minstd_rand random(seed);
		const bitstream::Randomizer randomizer(0x1a9);
		// The last frame has a marker after it too, and then the puncturing's period ends
		std::vector<uint8_t> sent;
		_frames.resize(frameCount);
		for (Frame& frame : _frames)
		{
			std::ranges::generate(frame, [&random] { return static_cast<uint8_t>(random() >> 8); });
			std::ranges::copy(bitstream::CcsdsFrameDecoder::kMarker, frame.begin());
			frame[4] = 0x43; // the version, and the number of the satellite
			SetNumber(frame, static_cast<size_t>(&frame - _frames.data()));
			AddCheckBytes(frame);
			const size_t first = sent.size();
			sent.insert(sent.end(), frame.begin(), frame.end());
			randomizer.Apply(std::span(sent).subspan(first + kMarkerBytes));
		}
		sent.insert(sent.end(), bitstream::CcsdsFrameDecoder::kMarker.begin(),
			bitstream::CcsdsFrameDecoder::kMarker.end());
		do
			sent.push_back(0x55);
		while (sent.size() % kPlaces.size() != 0);

		std::vector<uint8_t> first(sent.size());
		std::vector<uint8_t> second(sent.size());
		_code.Encode(sent, 0, first, second);
		_symbols.resize(8 * sent.size() / kPlaces.size() * 2);
		for (size_t bit = 0; bit < 8 * sent.size(); ++bit)
		{
			const auto send = [&](const std::vector<uint8_t>& coded, int place)
			{
				if (place < 0)
					return;
				const float value = (coded[bit / 8] >> (7 - bit % 8) & 1) != 0 ? -std::numbers::sqrt2_v<float> / 2
					: std::numbers::sqrt2_v<float> / 2;
				const size_t part = bit / kPlaces.size() * 4 + static_cast<size_t>(place);
				_symbols[part / 2] += part % 2 == 0 ? std::complex(value, 0.0f) : std::complex(0.0f, value);
			};
			send(first, kPlaces[bit % kPlaces.size()].first);
			send(second, kPlaces[bit % kPlaces.size()].second);
		}
	}

	const std::vector<Frame>& Frames() const { return _frames; }
	// Of a frame with these bytes, or nothing if it isn't one of these
	std::optional<size_t> NumberOf(const Frame& frame) const
	{
		const size_t number = size_t{frame[6]} << 16 | size_t{frame[7]} << 8 | frame[8];
		return number < _frames.size() && _frames[number] == frame ? std::optional(number) : std::nullopt;
	}

	// Of the first frame, or of another one, in samples. Another one can be between two of them.
	static double PlaceOf(double frame, double sampleRate)
	{
		return (kLeadSymbols + frame * kSymbolRate / kFrameRate) * sampleRate / kSymbolRate;
	}

	// The whole signal in noise. Es/N0 in dB, and the carrier in Hz.
	std::vector<std::complex<float>> Samples(double sampleRate, double esN0, double carrier = 0) const
	{
		std::vector<float> pulse(2 * kReach * kSteps + 2);
		for (size_t i = 0; i < pulse.size(); ++i)
			pulse[i] = static_cast<float>(PulseAt(static_cast<double>(i) / kSteps - kReach));
		const double step = kSymbolRate / sampleRate;
		const auto count = static_cast<size_t>((static_cast<double>(_symbols.size()) + 2 * kLeadSymbols) / step);
		std::vector<std::complex<float>> samples(count);
		std::minstd_rand random(_seed);
		std::normal_distribution<float> noise(0, kNoiseLevel * static_cast<float>(std::sqrt(0.5 / step)));
		const auto level = kNoiseLevel * static_cast<float>(std::pow(10, esN0 / 20));
		for (size_t n = 0; n < count; ++n)
		{
			const double place = static_cast<double>(n) * step - kLeadSymbols; // in symbols
			const auto first = static_cast<ptrdiff_t>(std::ceil(place)) - kReach;
			std::complex<float> sum;
			const auto last = std::min(first + 2 * kReach, static_cast<ptrdiff_t>(_symbols.size()));
			for (ptrdiff_t k = std::max(first, ptrdiff_t{0}); k < last; ++k)
			{
				sum += _symbols[static_cast<size_t>(k)]
					* pulse[static_cast<size_t>(std::lround((place - static_cast<double>(k) + kReach) * kSteps))];
			}
			const double turns = carrier * static_cast<double>(n) / sampleRate;
			const auto phase = static_cast<float>(2 * std::numbers::pi * (turns - std::floor(turns)));
			samples[n] = level * sum * std::polar(1.0f, phase) + std::complex(noise(random), noise(random));
		}
		return samples;
	}

private:
	static constexpr size_t kMarkerBytes = 4;
	static constexpr size_t kCodewords = 4;
	static constexpr std::array<bitstream::ConvolutionalCode::Places, 3> kPlaces = {{{0, 1}, {-1, 3}, {2, -1}}};
	static constexpr int kReach = 8; // symbols on each side of a pulse
	static constexpr int kSteps = 256; // of the pulse in a symbol

	// As the satellite does
	static void SetNumber(Frame& frame, size_t number)
	{
		frame[6] = static_cast<uint8_t>(number >> 16);
		frame[7] = static_cast<uint8_t>(number >> 8);
		frame[8] = static_cast<uint8_t>(number);
	}

	// They are what is missing in a codeword of which only the data is known
	static void AddCheckBytes(Frame& frame)
	{
		using bitstream::ReedSolomon;
		constexpr size_t kDataBytes = ReedSolomon::kCodewordBytes - ReedSolomon::kCcsds.checkBytes;
		static const ReedSolomon reedSolomon(ReedSolomon::kCcsds);
		std::array<uint8_t, ReedSolomon::kCcsds.checkBytes> missing;
		std::iota(missing.begin(), missing.end(), static_cast<uint8_t>(kDataBytes));
		for (size_t number = 0; number < kCodewords; ++number)
		{
			std::array<uint8_t, ReedSolomon::kCodewordBytes> codeword;
			for (size_t i = 0; i < codeword.size(); ++i)
				codeword[i] = frame[kMarkerBytes + number + i * kCodewords];
			reedSolomon.Correct(codeword, missing);
			for (size_t i = kDataBytes; i < codeword.size(); ++i)
				frame[kMarkerBytes + number + i * kCodewords] = codeword[i];
		}
	}

	// Root raised cosine with a roll-off of 0.6
	static double PulseAt(double time)
	{
		constexpr double kPi = std::numbers::pi;
		constexpr double kRollOff = 0.6;
		if (std::abs(time) < 1e-9)
			return 1 - kRollOff + 4 * kRollOff / kPi;
		if (std::abs(std::abs(4 * kRollOff * time) - 1) < 1e-9)
		{
			const double angle = kPi / (4 * kRollOff);
			return kRollOff / std::numbers::sqrt2
				* ((1 + 2 / kPi) * std::sin(angle) + (1 - 2 / kPi) * std::cos(angle));
		}
		return (std::sin(kPi * time * (1 - kRollOff)) + 4 * kRollOff * time * std::cos(kPi * time * (1 + kRollOff)))
			/ (kPi * time * (1 - 16 * kRollOff * kRollOff * time * time));
	}

	bitstream::ConvolutionalCode _code{0171, 0133, kPlaces};
	unsigned _seed;
	std::vector<Frame> _frames;
	std::vector<std::complex<float>> _symbols;
};

} // namespace test
