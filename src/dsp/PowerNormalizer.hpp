// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <complex>
#include <cstddef>
#include <span>
#include <vector>

namespace dsp
{

// Gives a signal an average power of 1 around each sample, however it fades. It has the whole signal at once, so it
// needs no control loop.
class PowerNormalizer final
{
public:
	// The gain is calculated for the start of every block of so many samples, and is a line in between
	static constexpr size_t kBlockSamples = 16;

	// reach: how many blocks on each side count for the average
	PowerNormalizer(size_t reach, size_t maxSamples);

	// In place. Beyond the ends, there is silence.
	void Process(std::span<std::complex<float>> samples);

private:
	static float PowerOf(const std::complex<float>* block);
	static void Amplify(std::complex<float>* block, float gain, float nextGain);

	size_t _reach;
	std::vector<float> _powers; // of the blocks, with silence on both sides
};

} // namespace dsp
