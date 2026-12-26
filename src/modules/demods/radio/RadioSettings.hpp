// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/ITunable.hpp"

#include <array>
#include <filesystem>
#include <optional>
#include <span>
#include <string>

namespace modules
{

enum class RadioMode { Wfm, Nfm, Am, Usb, Lsb, Cw };
// The keys of the automatic gain. Slow and Fast are presets of its hang and decay, which differ between the modes.
enum class AgcSpeed { Off, Slow, Fast };
enum class AmDetector { Envelope, Sync };
enum class NoiseReduction { Off, Low, High };

// What every mode has
struct ModeSettings
{
	// Hz, from the radio's frequency. In LSB those of USB, mirrored.
	double lowEdge = 0;
	double highEdge = 0;
	std::optional<float> squelch; // dB of the full scale, empty = off
	double snapHz = 10; // the grid that a drag or a click in the spectrum snaps to, one of kSnapSteps

	bool operator==(const ModeSettings&) const = default;
};

// The automatic gain of AM, SSB and CW. FM has none: its audio doesn't depend on the strength of the signal.
struct AgcSettings
{
	bool isOn = true; // or a fixed gain
	double hang = 0; // seconds, one of kAgcHangs. Always 0 in AM, whose carrier never pauses.
	double decay = 1; // seconds, a time constant, one of kAgcDecays
	float maxGain = 100; // dB
	float fixedGain = 40; // dB, while it is off

	bool operator==(const AgcSettings&) const = default;
};

// What the Slow and Fast keys set
struct AgcPreset
{
	double hang = 0;
	double decay = 1;
};

struct AgcPresets
{
	AgcPreset slow;
	AgcPreset fast;
};

constexpr AgcPresets kAmAgcPresets = {.slow = {.decay = 1}, .fast = {.decay = 0.2}};
constexpr AgcPresets kSsbAgcPresets = {.slow = {.hang = 0.5, .decay = 1}, .fast = {.hang = 0.2, .decay = 0.2}};
constexpr AgcPresets kCwAgcPresets = {.slow = {.hang = 0.3, .decay = 0.5}, .fast = {.hang = 0.1, .decay = 0.1}};

// Each mode keeps its own, so that switching modes brings back what was used there last
struct WfmSettings
{
	ModeSettings common{.lowEdge = -100'000, .highEdge = 100'000, .snapHz = 100'000};
	double deEmphasis = 50; // µs, 0 = off
	bool stereo = true; // while the station sends a pilot tone
	bool rds = true;

	bool operator==(const WfmSettings&) const = default;
};

struct NfmSettings
{
	ModeSettings common{.lowEdge = -6'250, .highEdge = 6'250, .snapHz = 12'500};
	bool deEmphasis = true; // 750 µs
	std::optional<double> toneSquelch; // Hz: opens only for this CTCSS tone
	bool cutSubAudio = true; // below 300 Hz

	bool operator==(const NfmSettings&) const = default;
};

struct AmSettings
{
	ModeSettings common{.lowEdge = -4'500, .highEdge = 4'500, .snapHz = 5'000};
	AmDetector detector = AmDetector::Envelope;
	bool noiseBlanker = false;
	bool autoNotch = false; // it would also take away long notes of music
	AgcSettings agc{.hang = kAmAgcPresets.slow.hang, .decay = kAmAgcPresets.slow.decay};

	bool operator==(const AmSettings&) const = default;
};

// For USB and LSB
struct SsbSettings
{
	ModeSettings common{.lowEdge = 300, .highEdge = 2'700};
	bool noiseBlanker = true;
	bool autoNotch = true;
	NoiseReduction noiseReduction = NoiseReduction::Low;
	AgcSettings agc{.hang = kSsbAgcPresets.slow.hang, .decay = kSsbAgcPresets.slow.decay};

	bool operator==(const SsbSettings&) const = default;
};

struct CwSettings
{
	ModeSettings common{.lowEdge = -250, .highEdge = 250};
	double pitch = 700; // Hz: the tone that a signal at the radio's frequency gives
	bool peakFilter = true;
	bool noiseBlanker = true;
	// Fast, for the short gaps between characters and for weak signals
	AgcSettings agc{.hang = kCwAgcPresets.fast.hang, .decay = kCwAgcPresets.fast.decay};

	bool operator==(const CwSettings&) const = default;
};

// For the names of the files, see io::ExpandRecordingName()
constexpr const char* kDefaultRecordingName = "{date} {time} {mode} {freq}";

struct RadioSettings
{
	int version = 1;
	RadioMode mode = RadioMode::Wfm;
	WfmSettings wfm;
	NfmSettings nfm;
	AmSettings am;
	SsbSettings ssb;
	CwSettings cw;

	// Left alone by bookmarks
	std::string label; // empty: "Radio" and its number
	float volume = 0.7f; // 0 to 1, 0 = muted
	std::filesystem::path recordingFolder; // empty: the default
	std::string recordingName = kDefaultRecordingName; // empty: the default, too
	bool recordOnlyWhenOpen = true; // leaves out everything while the squelch is closed, in one file

	bool operator==(const RadioSettings&) const = default;
};

constexpr std::array<RadioMode, 6> kRadioModes = {
	RadioMode::Wfm, RadioMode::Nfm, RadioMode::Am, RadioMode::Usb, RadioMode::Lsb, RadioMode::Cw};
constexpr std::array<double, 3> kWfmDeEmphases = {50, 75, 0};
constexpr std::array<double, 4> kCwPitches = {500, 600, 700, 800};
// Hz: the grids of the Snap to list. 9 kHz and 10 kHz are those of AM broadcasting, 6.25, 12.5 and 25 kHz the channels
// of two-way radio, and a third of 25 kHz those of the air band in Europe, "8.33 kHz".
constexpr std::array<double, 13> kSnapSteps = {
	10, 100, 1'000, 5'000, 6'250, 25'000.0 / 3, 9'000, 10'000, 12'500, 25'000, 50'000, 100'000, 200'000};
constexpr float kLowestSquelch = -130; // dB
constexpr float kHighestSquelch = 0;
constexpr std::array<double, 13> kAgcHangs = {0, 0.05, 0.1, 0.15, 0.2, 0.25, 0.3, 0.4, 0.5, 0.75, 1, 1.5, 2};
constexpr std::array<double, 11> kAgcDecays = {0.05, 0.1, 0.2, 0.3, 0.5, 0.75, 1, 1.5, 2, 3, 5};
constexpr float kLowestAgcMaxGain = 20; // dB; the fixed gain goes down to 0 dB
constexpr float kHighestAgcGain = 100; // dB, of both

const char* ModeName(RadioMode mode); // "WFM"
// Those of the current mode
const ModeSettings& CurrentModeSettings(const RadioSettings& settings);
ModeSettings& CurrentModeSettings(RadioSettings& settings);
// Back to their defaults; USB and LSB share theirs
void ResetCurrentMode(RadioSettings& settings);

// Those of the current mode, or null in WFM and NFM
const AgcSettings* CurrentAgc(const RadioSettings& settings);
AgcSettings* CurrentAgc(RadioSettings& settings);
bool HasAgcHang(RadioMode mode);
// For AM, USB, LSB and CW
const AgcPresets& GetAgcPresets(RadioMode mode);
// The key that is lit, if any: Off while the AGC is off, Slow or Fast while its hang and decay are theirs
std::optional<AgcSpeed> AgcSpeedOf(RadioMode mode, const AgcSettings& agc);
// Off keeps the other values. Slow and Fast set their hang and decay, and leave the gains.
void SetAgcSpeed(RadioMode mode, AgcSettings& agc, AgcSpeed speed);

// From the radio's frequency, as the filter has them: in LSB they are negative
struct FilterEdges
{
	double low = 0;
	double high = 0;
};

FilterEdges GetFilterEdges(const RadioSettings& settings);

// The widths that the Filter keys offer
std::span<const double> FilterWidths(RadioMode mode);
// The edges that a Filter key sets
FilterEdges FilterPreset(RadioMode mode, double width);
void SetFilterWidth(RadioSettings& settings, double width);
// From the spectrum: one edge of the band as it is drawn, at an offset from the radio's frequency, so that in LSB the
// low one is the upper edge of USB's. Within the mode's limits, in whole Hz; where the band is the same on both sides,
// both edges move. WFM's width is fixed.
void SetBandEdge(RadioSettings& settings, BandEdge edge, double offset);
bool CanSetBandEdges(RadioMode mode);

// With every value at one of those that the radio has
RadioSettings LimitRadioSettings(RadioSettings settings);

// What the volume does to the audio. Squared, because the ear hears half the amplitude as only a little quieter.
inline float RadioGain(const RadioSettings& settings) { return settings.volume * settings.volume; }

} // namespace modules
