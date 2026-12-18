// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/sources/hackrf/HackRfSource.hpp"

#include "base/FrequencyText.hpp"
#include "modules/SettingsJson.hpp"

#include <algorithm>
#include <format>

namespace modules
{

// Where the device's tuner works
constexpr double kLowestTunerFrequency = 1e6;
constexpr double kHighestTunerFrequency = 6e9;
constexpr size_t kShownSerialDigits = 4;

HackRfSource::HackRfSource(HackRfControl& control, std::string serialNumber)
	: _control(control), _pipeline("hackrf front-end"),
	  _session(base::MakeRef<HackRfSession>(control, _pipeline, std::move(serialNumber)))
{
	_pipeline.SetDcBlock(Settings().dcBlock);
	_control.Add(_session);
	Send();
	UpdateStatus();
}

HackRfSource::~HackRfSource()
{
	if (_session->IsReleased())
		return;
	_request.isRunWanted = false;
	_request.isClosing = true;
	Send();
	_session->WaitUntilReleased();
}

void HackRfSource::SetSettings(const HackRfSettings& settings)
{
	HackRfSettings next = LimitHackRfSettings(settings);
	const HackRfSettings& last = _request.settings;
	if (!_lockHolder.empty())
	{
		next.sampleRate = last.sampleRate;
		next.filterWidth = last.filterWidth;
		next.decimation = last.decimation;
		next.ppm = last.ppm;
	}
	const bool needsNewRun = next.sampleRate != last.sampleRate || next.decimation != last.decimation;
	_request.settings = next;
	_pipeline.SetDcBlock(next.dcBlock);
	if (needsNewRun && _request.isRunWanted)
	{
		_isRestarting = true;
		RequestEnd(dsp::RunEnd::Restarting);
	}
	else
		Send();
}

void HackRfSource::Tune(double tunerHz, const dsp::Converter& converter)
{
	if (!_lockHolder.empty())
		return;
	_request.tunerFrequency = std::clamp(tunerHz, kLowestTunerFrequency, kHighestTunerFrequency);
	_request.converter = converter;
	Send();
}

void HackRfSource::Start()
{
	if (_status.state != SourceState::Stopped || _isClosing)
		return;
	BeginRun();
	UpdateStatus();
}

dsp::StreamInfo HackRfSource::RawStreamInfo() const
{
	return {
		.format = dsp::SampleFormat::Ci8,
		.sampleRate = Settings().sampleRate,
		.maxBlockSamples = kHackRfTransferSamples,
		.effectiveBits = EffectiveBits(dsp::SampleFormat::Ci8),
	};
}

dsp::StreamInfo HackRfSource::RecordStreamInfo() const
{
	return SourcePipeline::RecordStreamInfo(RawStreamInfo(), Settings().decimation);
}

void HackRfSource::BeginRun()
{
	_pipeline.BeginRun(RawStreamInfo(), Settings().decimation);
	_isRestarting = false;
	++_request.runId;
	_request.isRunWanted = true;
	_request.end = dsp::RunEnd::Stopped;
	Send();
}

void HackRfSource::Stop()
{
	if (!_request.isRunWanted && !_isRestarting)
		return;
	_isRestarting = false;
	RequestEnd(dsp::RunEnd::Stopped);
	UpdateStatus();
}

void HackRfSource::RequestEnd(dsp::RunEnd end)
{
	_request.isRunWanted = false;
	_request.end = end;
	_pipeline.AnnounceEnd();
	Send();
}

void HackRfSource::Update()
{
	_session->FetchReport();
	const bool wasRunGoing = !_pipeline.CanBeginRun();
	_pipeline.Update();
	if (wasRunGoing && _pipeline.CanBeginRun())
		HandleRunEnd();
	if (_isClosing && _pipeline.CanBeginRun())
		_pipeline.Close();
	_adcLevel = _pipeline.TakeRawLevel();
	UpdateStatus();
}

void HackRfSource::HandleRunEnd()
{
	// The report was sent before the pipeline ended the run
	const bool hasFailed = !_session->Report().error.IsEmpty();
	if (_isRestarting && !hasFailed)
	{
		BeginRun();
		return;
	}
	// Only matters to those that were told to expect another run
	_pipeline.CancelRestart();
	_isRestarting = false;
	// Also after a failure, when nobody has asked for the end: this run isn't wanted any longer
	RequestEnd(dsp::RunEnd::Stopped);
}

void HackRfSource::UpdateStatus()
{
	const HackRfReport& report = _session->Report();
	const bool isPresent = _control.IsPresent(SerialNumber());
	if (_pipeline.CanBeginRun())
		_status.state = isPresent ? SourceState::Stopped : SourceState::Unavailable;
	else if (!_request.isRunWanted && !_isRestarting)
		_status.state = SourceState::Stopping;
	else if (report.startedRunId == _request.runId || _isRestarting)
		_status.state = SourceState::Running;
	else
		_status.state = SourceState::Starting;

	_status.hardwareGaps = report.losses.gapCount;
	_status.longestHardwareGap = report.losses.longestGapBytes /
		(dsp::BytesPerSample(dsp::SampleFormat::Ci8) * Settings().sampleRate);
	_status.device = report.firmware.IsEmpty() ? base::FixedString<96>(Label()) :
		base::FixedString<96>::Format("{} · fw {}", Label(), report.firmware.View());
	if (_status.state == SourceState::Unavailable)
		_status.error = "The HackRF isn't connected";
	else if (_status.state == SourceState::Stopped)
		_status.error = report.error;
	else
		_status.error = {};
}

void HackRfSource::Close()
{
	_isClosing = true;
	Stop();
	_request.isClosing = true;
	Send();
	if (_pipeline.CanBeginRun())
		_pipeline.Close();
}

std::string HackRfSource::SaveState() const
{
	return SettingsToJson(Settings());
}

std::expected<void, std::string> HackRfSource::LoadState(std::string_view json, StateUse)
{
	const std::expected<HackRfSettings, std::string> settings = SettingsFromJson<HackRfSettings>(json);
	if (!settings)
		return std::unexpected(settings.error());
	SetSettings(*settings);
	return {};
}

std::string HackRfSource::ProposeBookmarkName() const
{
	return base::MegahertzText(CenterFrequency()) + " Baseband";
}

FrequencyRange HackRfSource::GetTunableRange() const
{
	const double halfSpan = SampleRate() / 2;
	if (!_lockHolder.empty())
		return {CenterFrequency() - halfSpan, CenterFrequency() + halfSpan};
	// A converter may turn the range around
	const auto [lowest, highest] = std::minmax(
		{_request.converter.ToRf(kLowestTunerFrequency), _request.converter.ToRf(kHighestTunerFrequency)});
	return {lowest - halfSpan, highest + halfSpan};
}

std::string HackRfSource::DescribeHardware(IqStreamKind stream) const
{
	const HackRfSettings& settings = Settings();
	// The samples as received aren't changed by it
	const bool isAsReceived = stream == IqStreamKind::Record && settings.decimation == 1;
	const bool isDcBlocked = settings.dcBlock && !isAsReceived;
	const std::string converter = _request.converter.Describe();
	return std::format("{}, LNA {} dB, VGA {} dB{}{}{}{}{}", Label(), settings.lnaGain, settings.vgaGain,
		settings.preamp ? ", Preamp" : "", settings.biasTee ? ", Bias-T" : "", isDcBlocked ? ", DC block" : "",
		converter.empty() ? "" : "; ", converter);
}

std::vector<SourceDevice> HackRfProvider::Devices() const
{
	std::vector<SourceDevice> devices;
	for (const HackRfListing& listing : _control.Devices())
	{
		const std::string& serial = listing.serialNumber;
		const size_t shownFrom = serial.size() - std::min(serial.size(), kShownSerialDigits);
		devices.push_back({.id = serial, .label = std::format("{} · {}", listing.name, serial.substr(shownFrom))});
	}
	return devices;
}

std::unique_ptr<IIqSource> HackRfProvider::Create(ModuleContext&, std::string_view deviceId)
{
	return std::make_unique<HackRfSource>(_control, std::string(deviceId));
}

} // namespace modules
