// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "base/FixedString.hpp"
#include "dsp/BlockStream.hpp"
#include "modules/Band.hpp"
#include "modules/IModule.hpp"

#include <cstdint>
#include <expected>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace modules
{

enum class SourceState
{
	Unavailable, // can't be started: no device, no file
	Stopped,
	Starting,
	Running,
	Stopping
};

struct SourceStatus
{
	SourceState state = SourceState::Stopped;
	uint32_t hardwareGaps = 0; // since the run started
	double longestHardwareGap = 0; // seconds
	base::FixedString<96> device; // "HackRF One · fw 2024.02.1"
	base::FixedString<128> error; // why it stopped or can't start
};

// The transport bar under the waterfall
class ITransport
{
public:
	virtual ~ITransport() = default;

	virtual double Duration() const = 0; // seconds
	virtual double Position() const = 0;
	virtual void Seek(double seconds) = 0;
	// The level along the whole recording, from 0 to 1 at evenly spaced points. Empty until it is known.
	virtual std::span<const float> Envelope() const = 0;
};

// A source that plays files. Which one is part of its settings.
class IFileSource
{
public:
	virtual ~IFileSource() = default;

	virtual const std::filesystem::path& File() const = 0; // empty: none
	// Stops what is playing. If the file can't be played, the status says why.
	virtual void OpenFile(const std::filesystem::path& file) = 0;
};

enum class IqStreamKind
{
	Dsp,
	Record
};

// An SDR or a played file. Delivers the DSP stream and the Record stream.
class IIqSource : public IModule
{
public:
	virtual void Start() = 0;
	virtual void Stop() = 0;
	virtual SourceStatus GetStatus() const = 0;

	// Everything the span can be moved over at the moment. While locked, and for the player, only the current span.
	virtual FrequencyRange GetTunableRange() const = 0;
	// Both together, so that a block is never marked with a mix of old and new values. The tuner goes as near to the
	// frequency as it can.
	virtual void Tune(double tunerHz, const dsp::Converter& converter) = 0;

	// The span, known even while no blocks arrive
	virtual double CenterFrequency() const = 0; // Hz, RF: as tuned, or as stored in the file
	virtual double SampleRate() const = 0; // of the DSP stream, as set
	// The Record stream as the settings make it, also known while no blocks arrive. Without a file, its rate is 0.
	virtual dsp::StreamInfo RecordStreamInfo() const = 0;

	// While a module records that needs it, refuses every setting that would interrupt the samples
	virtual void SetLock(std::string_view holder) = 0; // the label of that module, empty = not locked

	// For the description of a recording, with the converter: "HackRF One, LNA 24 dB, VGA 30 dB; RF = SDR + 9750 MHz"
	// The processing is that of the stream which is recorded.
	virtual std::string DescribeHardware(IqStreamKind stream) const = 0;

	virtual dsp::BlockStream& DspStream() = 0;
	virtual dsp::BlockStream& RecordStream() = 0;

	// Optional abilities, null when the source doesn't have them at the moment
	virtual IFileSource* AsFileSource() { return nullptr; }
	virtual ITransport* Transport() { return nullptr; }
};

struct SourceDevice
{
	std::string id; // serial number
	std::string label; // "HackRF One · 2b5a"
};

// One per kind of source. Lists the devices for the source picker and creates the sources.
class ISourceProvider
{
public:
	virtual ~ISourceProvider() = default;

	virtual std::string_view TypeId() const = 0;
	virtual std::string_view Name() const = 0;
	virtual bool PlaysFiles() const { return false; } // then its sources have AsFileSource(), and the user picks a file
	// Why its sources can't play the file, for the user, without opening it in one of them
	virtual std::expected<void, std::string> CheckFile(const std::filesystem::path&) const { return {}; }
	virtual std::vector<SourceDevice> Devices() const = 0; // the last known list, refreshed in the background
	virtual std::unique_ptr<IIqSource> Create(ModuleContext& context, std::string_view deviceId) = 0;
};

} // namespace modules
