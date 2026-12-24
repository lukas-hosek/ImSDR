// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "dsp/IqBalancer.hpp"

#include <algorithm>
#include <cmath>

namespace dsp
{

constexpr double kFadeSeconds = 0.02; // a step would click

void IqBalancer::Interrupt()
{
	_estimator.Interrupt();
	_received = {};
}

void IqBalancer::Reset()
{
	_estimator.Reset();
	_applied = {};
	_received = {};
}

void IqBalancer::Process(std::span<std::complex<float>> samples)
{
	while (!samples.empty())
	{
		const std::span<std::complex<float>> piece = samples.first(std::min(samples.size(), kPieceLength));
		samples = samples.subspan(piece.size());
		_estimator.Add(piece);
		MoveTowardsEstimate(piece.size());

		// At the end of a block the next samples aren't known yet. Waiting for them would delay the signal, and without
		// them only the correction of the last few samples is slightly off.
		const std::span<const std::complex<float>> following = samples.first(std::min(samples.size(), kReach));
		const auto pieceEnd = std::copy_n(piece.data(), piece.size(), &_received[kReach]);
		const auto followingEnd = std::copy_n(following.data(), following.size(), pieceEnd);
		std::fill_n(followingEnd, kReach - following.size(), 0.0f);

		RemoveImage(piece);
		std::copy_n(&_received[piece.size()], kReach, _received.begin());
	}
}

void IqBalancer::MoveTowardsEstimate(size_t sampleCount)
{
	const double weight = 1 - std::exp(-static_cast<double>(sampleCount) / _sampleRate / kFadeSeconds);
	const IqImbalance& estimate = _estimator.Result();
	_applied.offset += weight * (estimate.offset - _applied.offset);
	_applied.slope += weight * (estimate.slope - _applied.slope);
}

// Subtracts offset * conj(sample), and slope times the conjugated samples after a filter whose response is the
// frequency itself. As a part of half the sample rate, it is off by up to 0.04 below 0.75, and by 0.17 at 0.9.
void IqBalancer::RemoveImage(std::span<std::complex<float>> corrected) const
{
	// For the differences between the samples after and before, fitted from 0 to 0.9
	static constexpr std::array<float, kReach> kRamp = {
		0.311991185f, -0.146745641f, 0.0880468669f, -0.0565081629f, 0.0363699592f, -0.0224402222f};

	// A factor times conj(value) is value * straight + swapped value * crossed
	struct ConjugateFactor
	{
		explicit ConjugateFactor(std::complex<float> factor)
			: straight(base::Float8::Repeat({factor.real(), -factor.real()})), crossed(factor.imag()) {}

		base::Float8 straight;
		base::Float8 crossed;
	};
	const ConjugateFactor offset{std::complex<float>(-_applied.offset)};
	// The differences are turned by 90 degrees against the filter's result
	const ConjugateFactor slope{std::complex<float>(_applied.slope * std::complex<double>(0, 1))};

	// Four results at once
	const auto calculate = [&](size_t i)
	{
		const std::complex<float>* const sample = &_received[kReach + i];
		base::Float8 ramp;
		for (size_t distance = 1; distance <= kReach; ++distance)
		{
			const base::Float8 difference =
				base::Float8::Load(sample + distance) - base::Float8::Load(sample - distance);
			ramp = MultiplyAdd(difference, base::Float8(kRamp[distance - 1]), ramp);
		}
		const base::Float8 received = base::Float8::Load(sample);
		base::Float8 result = MultiplyAdd(received, offset.straight, received);
		result = MultiplyAdd(SwapRealImaginary(received), offset.crossed, result);
		result = MultiplyAdd(ramp, slope.straight, result);
		return MultiplyAdd(SwapRealImaginary(ramp), slope.crossed, result);
	};
	size_t i = 0;
	for (; i + base::Float8::kComplexSize <= corrected.size(); i += base::Float8::kComplexSize)
		calculate(i).Store(&corrected[i]);
	if (i < corrected.size())
	{
		std::array<std::complex<float>, base::Float8::kComplexSize> last;
		calculate(i).Store(last.data());
		std::copy_n(last.begin(), corrected.size() - i, &corrected[i]);
	}
}

} // namespace dsp
