// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "base/FixedString.hpp"
#include "base/TripleBuffer.hpp"
#include "modules/SourcePipeline.hpp"
#include "modules/sources/sdr/SdrControl.hpp"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>

namespace modules
{

// What a source wants from its device. The control thread works towards the latest one.
template <class Settings>
struct SdrRequest
{
	Settings settings;
	double tunerFrequency = 100e6;
	dsp::Converter converter;

	uint32_t runId = 0; // the last run that has begun in the pipeline
	bool isRunWanted = false;
	dsp::RunEnd end = dsp::RunEnd::Stopped; // how to end the run if it isn't wanted any more
	bool isClosing = false;
};

// What the session tells its source. A kind of device may add its own.
struct SdrReport
{
	uint32_t startedRunId = 0; // the last run that has received samples
	uint32_t endedRunId = 0;
	dsp::RunEnd end = dsp::RunEnd::Stopped;
	base::FixedString<128> error; // why the last run couldn't start or ended by itself
	base::FixedString<32> firmware; // empty: not known yet, or this kind of device has none
};

// What to ask of a device whose clock runs so much too fast: it multiplies every frequency, so it gets a lower one
inline double CorrectForClock(double hz, double ppm) { return hz / (1 + ppm * 1e-6); }

// The half of a source that works with the device: it opens, starts and stops it, notices when it is gone, and marks
// the samples, which go straight into the source's pipeline. What differs between the kinds of SDR is in Types, and in
// the virtual methods. The methods that aren't here are in SdrSession.inl.
template <class Types>
class SdrSession : public ISdrSession
{
public:
	using Request = SdrRequest<typename Types::Settings>;

	const std::string& SerialNumber() const override { return _serialNumber; }

	// Main thread
	void Send(const Request& request);
	void FetchReport() { _reportToMain.Fetch(); }
	const typename Types::Report& Report() const { return _reportToMain.Get(); }
	// After a request that says it is closing: the device is closed, and the pipeline no longer used
	bool IsReleased() const { return _isReleased; }
	void WaitUntilReleased() const { _isReleased.wait(false); }

	// Control thread
	bool HasOpenDevice() const override { return _device != nullptr; }
	bool Work() override;

protected:
	SdrSession(typename Types::Control& control, SourcePipeline& pipeline, std::string serialNumber)
		: _control(control), _pipeline(pipeline), _serialNumber(std::move(serialNumber))
	{
	}

	// Control thread
	typename Types::Device& Device() { return *_device; } // only while it is open
	typename Types::Report& NextReport() { return _report; } // the base class sends it
	double SampleRate() const { return _sampleRate; } // of this run. Also on the device's thread.
	// For ApplySettings(), right before it tunes: when the samples will come from the new frequency. Without it, they
	// do once ApplySettings() has returned.
	void ExpectTuning(const Request& request, std::chrono::steady_clock::time_point begin)
	{
		_tuning.Write({request.tunerFrequency, request.converter, begin});
	}

	virtual void OnDeviceOpened() {}
	virtual void OnRunStarting() {} // before the device is opened
	// Only what has changed, as some of it disturbs the samples. Everything, if the device may not know it yet.
	virtual SdrResult ApplySettings(const Request& request) = 0;
	virtual SdrResult StartDevice() = 0;
	virtual void OnRunStarted() {}
	virtual void Poll() {} // once a second while it receives
	virtual void OnRunEnded() {} // also after one that couldn't start. Only if the device is still open.

	// The device's thread, which brings the samples
	virtual void MarkBlock(dsp::BlockInfo&) {} // with what only this kind of device knows
	// Publishes a block that write() fills. False if there is no free one: the consumers then see a gap.
	template <class Write>
	bool Deliver(dsp::SampleFormat format, int sampleCount, const Write& write);
	// Samples that never arrived: the consumers see a gap of this length
	void SkipSamples(uint64_t count) { _receivedSamples += count; }

private:
	// What the samples are marked with
	struct Tuning
	{
		double tunerFrequency = 0;
		dsp::Converter converter;
		std::chrono::steady_clock::time_point begin; // until then, the tuning before is still in the samples

		bool HasSameFrequency(const Tuning& other) const
		{
			return tunerFrequency == other.tunerFrequency && converter == other.converter;
		}
		// Another LO only changes what the frequencies are called
		bool HasSameSignal(const Tuning& other) const
		{
			return tunerFrequency == other.tunerFrequency && converter.IsMirroring() == other.converter.IsMirroring();
		}
	};

	void StartRun(const Request& request);
	SdrResult Open();
	SdrResult Apply(const Request& request);
	void CheckRun();
	void EndRun(dsp::RunEnd end, const std::string& error);
	void ReadFirmware();
	void SendReport() { _reportToMain.Write(_report); }

	typename Types::Control& _control;
	SourcePipeline& _pipeline;
	const std::string _serialNumber;
	base::TripleBuffer<Request> _requestToControl;
	base::TripleBuffer<typename Types::Report> _reportToMain;
	std::atomic<bool> _isReleased = false;

	// Control thread only
	typename Types::Report _report;
	uint32_t _runId = 0; // of the latest request
	bool _hasAskedForFirmware = false;
	std::unique_ptr<typename Types::Device> _device;
	bool _isStreaming = false;
	std::optional<Tuning> _appliedTuning; // none yet in this run
	std::chrono::steady_clock::time_point _nextPoll;

	base::TripleBuffer<Tuning> _tuning; // from the control thread to the device's

	// The device's thread only, or the control thread while nothing is received
	double _sampleRate = 0;
	uint64_t _receivedSamples = 0;
	std::optional<Tuning> _lastTuning; // of the last block in this run
};

template <class Types>
template <class Write>
bool SdrSession<Types>::Deliver(dsp::SampleFormat format, int sampleCount, const Write& write)
{
	_tuning.Fetch();
	const bool hasBegun = !_lastTuning || std::chrono::steady_clock::now() >= _tuning.Get().begin;
	const Tuning tuning = hasBegun ? _tuning.Get() : *_lastTuning;
	const base::Ref<dsp::Block> block = _pipeline.TryAcquire();
	if (block)
	{
		const std::chrono::duration<double> duration(sampleCount / _sampleRate);
		dsp::BlockInfo info = {
			.firstSample = _receivedSamples,
			.centerFrequency = tuning.converter.ToRf(tuning.tunerFrequency),
			.time = std::chrono::system_clock::now() -
				std::chrono::duration_cast<std::chrono::system_clock::duration>(duration),
			.retuned = _lastTuning && !tuning.HasSameSignal(*_lastTuning),
			.mirrored = tuning.converter.IsMirroring(),
			.converter = tuning.converter,
		};
		MarkBlock(info);
		block->Prepare(info, format, sampleCount);
		write(block->WritableBytes());
		_pipeline.Publish(block);
		_lastTuning = tuning;
	}
	_receivedSamples += static_cast<uint64_t>(sampleCount);
	return static_cast<bool>(block);
}

} // namespace modules
