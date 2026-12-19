// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "base/Simd.hpp"
#include "dsp/IqImbalanceEstimator.hpp"

#include <array>
#include <complex>
#include <span>

namespace dsp
{

// Removes the mirror images that a receiver's imbalance between I and Q leaves on the other side of the centre. It
// measures the imbalance all the time, so it follows the receiver's changes. The samples don't get delayed.
class IqBalancer final
{
public:
	explicit IqBalancer(double sampleRate) : _sampleRate(sampleRate), _estimator(sampleRate) {}

	void Process(std::span<std::complex<float>> samples);
	void Interrupt(); // the next samples don't follow on from the last ones
	// For another frequency, gain or filter. The last result stays until there is a new one, as it is often similar.
	void Restart() { _estimator.Restart(); }
	void Reset(); // as if new

private:
	static constexpr size_t kPieceLength = 256;
	static constexpr size_t kReach = 6; // the samples before and after each one that its correction needs

	void MoveTowardsEstimate(size_t sampleCount);
	// Of the samples in _received
	void RemoveImage(std::span<std::complex<float>> corrected) const;

	double _sampleRate;
	IqImbalanceEstimator _estimator;
	IqImbalance _applied; // follows the estimate slowly
	// As received: the last samples before the piece, the piece and the first ones after it. Vectors may read up to one
	// vector behind the end.
	std::array<std::complex<float>, kReach + kPieceLength + kReach + base::Float8::kComplexSize> _received = {};
};

} // namespace dsp
