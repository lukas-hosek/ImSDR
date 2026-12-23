// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

// The rest of SdrSource, only for the one .cpp file per kind of device that instantiates it
#include "base/FrequencyText.hpp"
#include "modules/SettingsJson.hpp"
#include "modules/sources/sdr/SdrSource.hpp"

#include <algorithm>
#include <format>

namespace modules
{

template <class Types>
SdrSource<Types>::SdrSource(typename Types::Control& control, std::string serialNumber)
	: _control(control), _knownChangeCount(control.ChangeCount()), _pipeline(std::format("{} front-end", Types::kTypeId)),
	  _session(base::MakeRef<typename Types::Session>(control, _pipeline, std::move(serialNumber)))
{
	_control.Add(_session);
	Send();
	UpdateStatus();
}

template <class Types>
SdrSource<Types>::~SdrSource()
{
	if (_session->IsReleased())
		return;
	_request.isRunWanted = false;
	_request.isClosing = true;
	Send();
	_session->WaitUntilReleased();
}

template <class Types>
void SdrSource<Types>::SetSettings(const typename Types::Settings& settings)
{
	typename Types::Settings next = Limit(settings);
	const typename Types::Settings& last = _request.settings;
	if (!_lockHolder.empty())
	{
		next.sampleRate = last.sampleRate;
		next.decimation = last.decimation;
		next.ppm = last.ppm;
		KeepLocked(next, last);
	}
	const bool needsNewRun = next.sampleRate != last.sampleRate || next.decimation != last.decimation;
	_request.settings = next;
	OnSettingsChanged();
	if (needsNewRun)
		SendWithNewRun();
	else
		Send();
}

template <class Types>
void SdrSource<Types>::Tune(double tunerHz, const dsp::Converter& converter)
{
	if (!_lockHolder.empty())
		return;
	const double frequency = std::clamp(tunerHz, Types::kTunerRange.lowest, Types::kTunerRange.highest);
	const bool needsNewRun = NeedsNewRun(_request.tunerFrequency, frequency);
	_request.tunerFrequency = frequency;
	_request.converter = converter;
	if (needsNewRun)
		SendWithNewRun();
	else
		Send();
}

template <class Types>
bool SdrSource<Types>::NeedsNewRun(double, double) const
{
	return false;
}

template <class Types>
void SdrSource<Types>::Start()
{
	if (_status.state != SourceState::Stopped || _isClosing)
		return;
	BeginRun();
	UpdateStatus();
}

template <class Types>
dsp::StreamInfo SdrSource<Types>::RecordStreamInfo() const
{
	return SourcePipeline::RecordStreamInfo(RawStreamInfo(), Settings().decimation);
}

template <class Types>
void SdrSource<Types>::BeginRun()
{
	_pipeline.BeginRun(RawStreamInfo(), Settings().decimation, KeptCenter());
	_isRestarting = false;
	++_request.runId;
	_request.isRunWanted = true;
	_request.end = dsp::RunEnd::Stopped;
	Send();
}

template <class Types>
void SdrSource<Types>::SendWithNewRun()
{
	if (!_request.isRunWanted)
	{
		Send();
		return;
	}
	_isRestarting = true;
	RequestEnd(dsp::RunEnd::Restarting);
}

template <class Types>
void SdrSource<Types>::Stop()
{
	if (!_request.isRunWanted && !_isRestarting)
		return;
	_isRestarting = false;
	RequestEnd(dsp::RunEnd::Stopped);
	UpdateStatus();
}

template <class Types>
void SdrSource<Types>::RequestEnd(dsp::RunEnd end)
{
	_request.isRunWanted = false;
	_request.end = end;
	_pipeline.AnnounceEnd();
	Send();
}

template <class Types>
void SdrSource<Types>::Update()
{
	_session->FetchReport();
	const bool wasRunGoing = !_pipeline.CanBeginRun();
	_pipeline.Update();
	if (wasRunGoing && _pipeline.CanBeginRun())
		HandleRunEnd();
	if constexpr (!Types::kHasUniqueSerialNumbers)
		ForgetBiasTee();
	if (_isClosing && _pipeline.CanBeginRun())
		_pipeline.Close();
	_adcLevel = TakeAdcLevel();
	UpdateStatus();
}

template <class Types>
void SdrSource<Types>::HandleRunEnd()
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

// Once a device was plugged in or unplugged, another one may have this serial number, with an antenna that must not get
// the voltage. Only the one that is receiving is certainly still the same.
template <class Types>
void SdrSource<Types>::ForgetBiasTee()
{
	if (!_pipeline.CanBeginRun() || _knownChangeCount == _control.ChangeCount())
		return;
	_knownChangeCount = _control.ChangeCount();
	if (!Settings().biasTee)
		return;
	_request.settings.biasTee = false;
	Send();
}

template <class Types>
void SdrSource<Types>::UpdateStatus()
{
	const SdrReport& report = _session->Report();
	const bool isPresent = _control.IsPresent(SerialNumber());
	if (_pipeline.CanBeginRun())
		_status.state = isPresent ? SourceState::Stopped : SourceState::Unavailable;
	else if (!_request.isRunWanted && !_isRestarting)
		_status.state = SourceState::Stopping;
	else if (report.startedRunId == _request.runId || _isRestarting)
		_status.state = SourceState::Running;
	else
		_status.state = SourceState::Starting;

	_status.device = DescribeDevice();
	if (_status.state == SourceState::Unavailable)
		_status.error = base::FixedString<128>::Format("The {} isn't connected", Types::kShortName);
	else if (_status.state == SourceState::Stopped)
		_status.error = report.error;
	else
		_status.error = {};
}

template <class Types>
base::FixedString<96> SdrSource<Types>::DescribeDevice() const
{
	const std::string_view firmware = Report().firmware.View();
	return firmware.empty() ? base::FixedString<96>(Types::kName) :
		base::FixedString<96>::Format("{} · fw {}", Types::kName, firmware);
}

template <class Types>
void SdrSource<Types>::Close()
{
	_isClosing = true;
	Stop();
	_request.isClosing = true;
	Send();
	if (_pipeline.CanBeginRun())
		_pipeline.Close();
}

// The Bias-T is never stored, so a source always begins with it off, also after a restart or when it becomes active
// again. An antenna that shorts DC must not get the voltage only because the Bias-T was on the last time.
template <class Types>
std::string SdrSource<Types>::SaveState() const
{
	typename Types::Settings saved = Settings();
	saved.biasTee = false;
	return SettingsToJson(saved);
}

template <class Types>
std::expected<void, std::string> SdrSource<Types>::LoadState(std::string_view json, StateUse)
{
	std::expected<typename Types::Settings, std::string> settings = SettingsFromJson<typename Types::Settings>(json);
	if (!settings)
		return std::unexpected(settings.error());
	// Whatever the JSON says, which the user may have edited
	settings->biasTee = Settings().biasTee;
	SetSettings(*settings);
	return {};
}

template <class Types>
std::string SdrSource<Types>::ProposeBookmarkName() const
{
	return base::MegahertzText(CenterFrequency()) + " Baseband";
}

template <class Types>
FrequencyRange SdrSource<Types>::GetTunableRange() const
{
	const double halfSpan = SampleRate() / 2;
	if (!_lockHolder.empty())
		return {CenterFrequency() - halfSpan, CenterFrequency() + halfSpan};
	// A converter may turn the range around
	const auto [lowest, highest] = std::minmax(
		{_request.converter.ToRf(Types::kTunerRange.lowest), _request.converter.ToRf(Types::kTunerRange.highest)});
	return {lowest - halfSpan, highest + halfSpan};
}

template <class Types>
std::string SdrSource<Types>::DescribeHardware(IqStreamKind stream) const
{
	const std::string converter = _request.converter.Describe();
	return std::format(
		"{}, {}{}{}", Label(), DescribeSettings(stream), converter.empty() ? "" : "; ", converter);
}

} // namespace modules
