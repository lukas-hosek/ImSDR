// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <array>
#include <span>

namespace dsp
{

// Makes strong and weak signals equally loud. The gain falls at once and rises slowly.
class AutomaticGain final
{
public:
	// How loud a signal becomes: a little below the full scale, which is 1
	static constexpr float kTarget = 0.5f;

	explicit AutomaticGain(double sampleRate) : _sampleRate(sampleRate) {}

	// How fast the gain rises when the signal becomes weaker, as a time constant. 0 keeps the gain that it has.
	void SetRecovery(double seconds);
	// levels: how strong the signal is at each sample. Audio that isn't higher than the level there never exceeds
	// kTarget. It is delayed by 2 ms, so that the gain has already fallen when a strong signal begins.
	void Process(std::span<float> audio, std::span<const float> levels);
	// For another signal
	void Reset();

private:
	static constexpr size_t kPieceSamples = 48;

	void FinishPiece();

	double _sampleRate;
	double _recovery = 0;
	float _decay = 1; // of the level in one piece

	// The gain follows a line from the beginning to the end of each piece
	std::array<float, 2 * kPieceSamples> _delayed = {};
	size_t _position = 0; // in _delayed
	float _loudest = 0; // in the piece that comes in
	float _level = kTarget / 100;
	float _gain = 100;
	float _gainStep = 0;
};

} // namespace dsp
