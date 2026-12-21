// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/recorder/BasebandPanel.hpp"

#include "modules/panels/RecordingText.hpp"

#include <algorithm>
#include <format>
#include <imgui.h>
#include <imgui_bevel/Form.hpp>
#include <imgui_bevel/GreyedOut.hpp>
#include <vector>

namespace modules
{

constexpr double kDiskCheckInterval = 2; // seconds
constexpr double kShortTimeLeft = 5 * 60; // seconds: then the disk is shown in amber
constexpr const char* kBasebandNameFields = "{date}, {time}, {freq}, {rate} and {format}";

// "8 MS/s", "250 kS/s"
static std::string SampleRateText(double rate)
{
	return rate >= 1e6 ? std::format("{:.4g} MS/s", rate / 1e6) : std::format("{:.4g} kS/s", rate / 1e3);
}

static std::vector<bevel::KeySpec> MakeSliceWidthKeys()
{
	std::vector<bevel::KeySpec> keys;
	for (const int width : kSliceWidths)
		keys.push_back({SliceWidthName(width)});
	return keys;
}

BasebandPanel::BasebandPanel(BasebandRecorder& recorder, IPanelHost& host)
	: _recorder(recorder), _host(host), _widthKeys("width", MakeSliceWidthKeys())
{
}

std::string BasebandPanel::Summary() const
{
	if (_recorder.Settings().capture == BasebandCapture::Full)
		return "full span";
	const std::string summary = std::format("slice {:.3f}", _recorder.GetBand().center / 1e6);
	return _recorder.IsSliceTooWide() ? summary + " · span too narrow" : summary;
}

void BasebandPanel::DrawBody()
{
	BasebandSettings settings = _recorder.Settings();
	const bool isSlice = settings.capture == BasebandCapture::Slice;
	const int clicked = bevel::Form::KeyRow(
		"Capture", _captureKeys, isSlice ? 0b10 : 0b01, kPanelControlColumn, IsLocked() ? ~0u : 0u);
	if (clicked >= 0)
		settings.capture = clicked == 1 ? BasebandCapture::Slice : BasebandCapture::Full;
	if (isSlice)
		DrawSlice(settings);
	else
		DrawDisk();
	DrawFormat(settings);
	_recordingRows.Render(_recorder, settings.recordingFolder, _recorder.DefaultRecordingFolder(),
		settings.recordingName, std::string(kDefaultBasebandName).c_str(), kBasebandNameFields, _host,
		kPanelControlColumn);
	if (settings != _recorder.Settings())
		_recorder.SetSettings(settings);
}

void BasebandPanel::DrawSlice(BasebandSettings& settings)
{
	const auto current = std::ranges::find(kSliceWidths, settings.sliceWidth) - kSliceWidths.begin();
	const int clicked =
		bevel::Form::KeyRow("Width", _widthKeys, 1u << current, kPanelControlColumn, IsLocked() ? ~0u : 0u);
	if (clicked >= 0)
		settings.sliceWidth = kSliceWidths.at(static_cast<size_t>(clicked));

	const dsp::StreamInfo stream = _recorder.Stream();
	if (stream.sampleRate <= 0)
		bevel::Form::Caption("Slice of the span");
	else if (_recorder.IsSliceTooWide())
		bevel::Form::Caption("Wider than the span, so it can't be recorded");
	else
	{
		const dsp::SampleFormat format = _recorder.FileFormat();
		const double byteRate = stream.sampleRate * dsp::BytesPerSample(format);
		bevel::Form::Caption(std::format("{} · {} · {:.4g} MB/s", SampleRateText(stream.sampleRate),
			dsp::NameOf(format), byteRate / 1e6).c_str());
	}
}

const std::optional<io::DiskSpace>& BasebandPanel::Disk()
{
	const std::filesystem::path folder = _recorder.RecordingFolder();
	if (folder != _diskFolder || ImGui::GetTime() >= _nextDiskCheck)
	{
		_disk = io::GetDiskSpace(folder);
		_diskFolder = folder;
		_nextDiskCheck = ImGui::GetTime() + kDiskCheckInterval;
	}
	return _disk;
}

void BasebandPanel::DrawDisk()
{
	const dsp::StreamInfo stream = _recorder.Stream();
	const dsp::SampleFormat format = _recorder.FileFormat();
	const std::optional<io::DiskSpace>& disk = Disk();
	const double byteRate = stream.sampleRate * dsp::BytesPerSample(format);
	const double secondsLeft = disk && byteRate > 0 ? static_cast<double>(disk->freeBytes) / byteRate : 0;

	bevel::Form::Row("Disk", kPanelControlColumn);
	const float used = disk && disk->totalBytes > 0
		? 1 - static_cast<float>(static_cast<double>(disk->freeBytes) / static_cast<double>(disk->totalBytes)) : 0;
	_diskMeter.RenderWithoutPeak(used, disk && byteRate > 0 && secondsLeft < kShortTimeLeft);

	if (stream.sampleRate <= 0)
		return;
	const bool isAsReceived = _recorder.IsAsReceived() && format == stream.format;
	std::string caption = std::format("{}{} · {}", dsp::NameOf(format), isAsReceived ? " as received" : "",
		SampleRateText(stream.sampleRate));
	if (disk)
		caption += " · " + TimeLeftText(secondsLeft);
	bevel::Form::Caption(caption.c_str());
}

// Samples as received are kept as they are, unless the user wants another format. A slice or a decimated stream has
// none of its own that is worth keeping, see RecordedFormat().
void BasebandPanel::DrawFormat(BasebandSettings& settings)
{
	const dsp::StreamInfo stream = _recorder.Stream();
	const bool isRaw = _recorder.IsAsReceived();
	std::vector<std::string> labels;
	std::vector<BasebandFormat> formats;
	if (isRaw)
	{
		labels.push_back(std::format("SigMF · native ({})", dsp::NameOf(stream.format)));
		formats.push_back(BasebandFormat::Native);
	}
	for (const auto& [format, sampleFormat] : {std::pair{BasebandFormat::Ci16, dsp::SampleFormat::Ci16},
			 std::pair{BasebandFormat::Cf32, dsp::SampleFormat::Cf32}})
	{
		if (isRaw && stream.format == sampleFormat)
			continue; // the same as native
		labels.push_back(std::format("SigMF · {}", dsp::NameOf(sampleFormat)));
		formats.push_back(format);
	}

	// What the file gets, also if the user's choice was made for another kind of stream
	const dsp::SampleFormat fileFormat = _recorder.FileFormat();
	int current = 0;
	for (size_t i = 0; i < formats.size(); ++i)
		if (RecordedFormat(formats[i], stream, isRaw) == fileFormat && (formats[i] == settings.format || !isRaw))
			current = static_cast<int>(i);
	bevel::Form::Row("Format", kPanelControlColumn);
	const bevel::GreyedOut greyedOut(IsLocked());
	if (_formatList.Render(current, labels))
		settings.format = formats[static_cast<size_t>(current)];
}

void RegisterBasebandRecorder(PanelRegistry& panels)
{
	panels.Add(BasebandRecorder::kTypeId, [](IModule& module, IPanelHost& host) -> std::unique_ptr<IModulePanel>
	{
		return std::make_unique<BasebandPanel>(static_cast<BasebandRecorder&>(module), host);
	});
}

} // namespace modules
