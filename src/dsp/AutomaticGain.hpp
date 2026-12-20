// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include <array>
#include <optional>
#include <span>

namespace dsp
{

// Makes strong and weak signals equally loud. The gain falls at once, stays down for the hang, and then rises slowly.
class AutomaticGain final
{
public:
	// How loud a signal becomes: a little below the full scale, which is 1
	static constexpr float kTarget = 0.5f;

	explicit AutomaticGain(double sampleRate);

	// How long the gain stays down after the last piece that was at least as strong as the level. 0 = not at all.
	void SetHang(double seconds);
	// How fast the gain rises after the hang, as a time constant
	void SetDecay(double seconds);
	// Linear. Noise without any signal isn't amplified more than this.
	void SetMaxGain(float gain);
	// Linear, in place of the automatic gain; empty for the automatic one. The audio is delayed all the same.
	void SetFixedGain(std::optional<float> gain);
	// levels: how strong the signal is at each sample. Audio that isn't higher than the level there never exceeds
	// kTarget. It is delayed by 2 ms, so that the gain has already fallen when a strong signal begins.
	void Process(std::span<float> audio, std::span<const float> levels);
	// For another signal
	void Reset();

private:
	static constexpr size_t kPieceSamples = 48;
	// 40 dB, until the first pieces have shown how strong the signal is
	static constexpr float kStartGain = 100;

	void FinishPiece();
	void FollowLevel();

	double _sampleRate;
	float _decay = 1; // of the level in one piece
	int _hangPieces = 0;
	float _lowestLevel = 0; // that of the highest gain
	std::optional<float> _fixedGain;

	// The gain follows a line from the beginning to the end of each piece
	std::array<float, 2 * kPieceSamples> _delayed = {};
	size_t _position = 0; // in _delayed
	float _loudest = 0; // in the piece that comes in
	float _level = kTarget / kStartGain;
	int _holdingPieces = 0; // left of the hang
	float _gain = kStartGain;
	float _gainStep = 0;
};

} // namespace dsp
