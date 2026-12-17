// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/demods/radio/RadioModule.hpp"

#include "base/FrequencyText.hpp"
#include "modules/SettingsJson.hpp"

#include <chrono>
#include <format>

namespace modules
{

constexpr std::chrono::milliseconds kRadioQueueDepth{250};

RadioModule::RadioModule(ModuleContext& context, int number)
	: _mixer(context.mixer), _number(number), _output(_mixer.AddInput()), _processor(_output),
	  _thread(_processor, std::format("radio {}", number))
{
	SendControl();
}

RadioModule::~RadioModule() { _mixer.RemoveInput(*_output); }

void RadioModule::SendControl()
{
	_processor.SetControl(_control);
	_thread.Wake();
}

void RadioModule::SetSettings(const RadioSettings& settings)
{
	_control.settings = LimitRadioSettings(settings);
	SendControl();
}

bool RadioModule::IsSpanTooNarrow() const
{
	const double spanWidth = _processor.SpanWidth();
	return spanWidth > 0 && GetBand().Width() > spanWidth;
}

std::string RadioModule::Label() const
{
	return Settings().label.empty() ? std::format("Radio {}", _number) : Settings().label;
}

std::string RadioModule::SaveState() const { return SettingsToJson(Settings()); }

std::expected<void, std::string> RadioModule::LoadState(std::string_view json, StateUse use)
{
	std::expected<RadioSettings, std::string> settings = SettingsFromJson<RadioSettings>(json);
	if (!settings)
		return std::unexpected(settings.error());
	if (use == StateUse::Bookmark)
	{
		settings->label = Settings().label;
		settings->volume = Settings().volume;
	}
	SetSettings(*settings);
	return {};
}

std::string RadioModule::ProposeBookmarkName() const
{
	return base::MegahertzText(_control.frequency) + " WFM";
}

void RadioModule::Close()
{
	// So that the rest of the audio fades out before the radio is removed from the mix
	_output->SetGain(0);
	_thread.Close();
}

void RadioModule::SetInput(dsp::BlockStream* dspStream) { _thread.SetInput(dspStream, kRadioQueueDepth); }

Band RadioModule::GetBand() const
{
	const double halfWidth = Settings().wfm.filterWidth / 2;
	return {_control.frequency, -halfWidth, halfWidth};
}

void RadioModule::SetCenter(double hz, const dsp::Converter& converter)
{
	if (hz == _control.frequency && converter == _control.converter)
		return;
	_control.frequency = hz;
	_control.converter = converter;
	SendControl();
}

} // namespace modules
