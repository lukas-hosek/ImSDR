// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "base/Simd.hpp"
#include "dsp/PhaseLockedLoop.hpp"

#include <array>
#include <complex>
#include <span>

namespace dsp
{

// Finds the pilot tone of an FM broadcast station and decodes its stereo audio
class StereoDecoder final
{
public:
	static constexpr double kPilotFrequency = 19'000;

	// Of the multiplex, the demodulated signal with the pilot tone at 19 kHz
	explicit StereoDecoder(double sampleRate);

	// Off: mono, also with a pilot tone
	void SetEnabled(bool isEnabled);
	// Whether the audio is stereo now: it is enabled, and the station sends a pilot tone
	bool IsStereo() const { return _isStereo; }
	// Writes left to the real part and right to the imaginary part. Everything above the audio is still there, for a
	// filter to remove. A switch between mono and stereo fades over 20 ms.
	void Process(std::span<const float> multiplex, std::complex<float>* channels);
	void Reset(); // starts again from nothing, with a step in the audio if it was in stereo

private:
	// The loop follows the pilot once for each piece, not for each sample. That is still far faster than it needs to.
	static constexpr size_t kPieceSamples = 32;

	// Decodes some samples of the same piece
	void ProcessPart(std::span<const float> multiplex, std::complex<float>* channels);
	void FinishPiece();
	void StartPiece();

	double _sampleRate;
	bool _isEnabled = true;
	bool _isStereo = false;
	// Of the pilot. The loop runs once for each piece, so its frequency is for a whole piece.
	PhaseLockedLoop _pilotLoop;
	std::complex<double> _oscillator; // at the current sample
	std::complex<double> _rotation; // from one sample to the next
	// The powers of the rotation: those for each element of a vector, and the one from one vector to the next
	alignas(32) std::array<float, base::Float8::kSize> _realTurns;
	alignas(32) std::array<float, base::Float8::kSize> _imaginaryTurns;
	std::complex<float> _vectorRotation;
	std::complex<double> _mixed; // the multiplex turned by the oscillator, summed over the piece
	size_t _position = 0; // in the piece
	double _smoothingShare;
	std::complex<double> _smoothed; // what is left of the pilot near 0 Hz
	double _averageShare;
	std::complex<double> _average; // the same, slower, to decide whether there is a pilot
	float _blend = 0; // 0 is mono and 1 stereo
	float _blendStep;
	float _differenceGain;
};

} // namespace dsp
