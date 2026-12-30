// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/demods/metop_ahrpt/MetopAhrptDisplay.hpp"

#include "modules/panels/PlotDrawing.hpp"

#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <format>
#include <imgui_bevel/Bevel.hpp>
#include <imgui_bevel/Form.hpp>
#include <imgui_bevel/GreyedOut.hpp>
#include <imgui_bevel/Style.hpp>
#include <span>
#include <utility>

namespace modules
{

constexpr float kLeastSnr = 4.5f; // dB: below it, more and more frames are lost
constexpr float kHighestSnr = 20.0f; // of the meter and the graph

// Both are powers of ten: the bar of the bit errors is empty at the first and full at the second
constexpr float kMostBitErrors = -1.0f;
constexpr float kFewestBitErrors = -7.0f;
constexpr float kCorrectableBytes = 16.0f; // in a codeword

// In px at 1x scale
constexpr float kSnrRowHeight = 36.0f;
constexpr float kSnrFontSize = 38.0f;
constexpr float kSnrTop = 4.0f; // in its row
constexpr float kSnrMeterLeft = 128.0f;
constexpr float kSnrMeterHeight = 18.0f;
constexpr float kHistoryHeight = 96.0f;
constexpr float kHistoryPadding = 3.0f; // above the highest SNR, and below 0 dB
constexpr float kLostBarWidth = 3.0f;
constexpr float kLostBarShare = 0.16f; // of the graph's height, where all frames are lost
constexpr ImVec2 kMinutesLabelOffset(5.0f, 5.0f);
constexpr float kLampDiameter = 8.0f;
constexpr float kErrorLabelLeft = 16.0f;
constexpr float kErrorMeterColumn = 11.0f + 100.0f; // from the edge of the window
constexpr float kErrorTextWidth = 82.0f;
constexpr float kNoSignalAlpha = 0.45f;

// JetBrains Mono has its baseline there, from the top of a line, in font sizes
constexpr float kBaseline = 0.86f;

static float ScaledToPixels(float size) { return std::round(size * bevel::DpiScale()); }

static bool IsTooWeak(const MetopAhrptReadings& readings)
{
	return readings.hasSignal && readings.snr < kLeastSnr;
}

static void TextAtPlace(ImVec2 position, ImU32 color, const char* text)
{
	ImGui::SetCursorScreenPos(position);
	ImGui::PushStyleColor(ImGuiCol_Text, color);
	ImGui::TextUnformatted(text);
	ImGui::PopStyleColor();
}

static void RenderQuality(bevel::LevelMeter& meter, float level, const MetopAhrptReadings& readings)
{
	if (IsTooWeak(readings))
		meter.RenderTooLow(level);
	else
		meter.RenderWithoutPeak(readings.hasSignal ? level : 0, false);
}

// "6.3e-7", or "< 2e-7" if no bit was wrong
static std::string BitErrorText(double share, bool isLimit)
{
	std::string text = isLimit ? std::format("< {:.0e}", share) : std::format("{:.1e}", share);
	// The exponent always has two digits
	if (const size_t zero = text.find("e-0"); zero != std::string::npos)
		text.erase(zero + 2, 1);
	return text;
}

// "115 800"
static std::string GroupedText(uint64_t number)
{
	std::string text = std::to_string(number);
	for (size_t place = text.size(); place > 3; place -= 3)
		text.insert(place - 3, 1, ' ');
	return text;
}

static std::string CountText(const MetopAhrptStatus& status, RecordingStatus::State recording)
{
	if (recording == RecordingStatus::State::Armed)
		return "no frames yet";
	if (status.receivedFrames == 0)
		return "not recording";
	return std::format("{} received, {} lost", GroupedText(status.receivedFrames), GroupedText(status.lostFrames));
}

MetopAhrptDisplay::MetopAhrptDisplay(std::unique_ptr<IConstellationView> constellation)
	: _constellation(std::move(constellation))
{
	_snrMeter.SetHeight(kSnrMeterHeight);
	_snrMeter.SetMark(kLeastSnr / kHighestSnr);
}

std::string MetopAhrptDisplay::SnrText(float snr) { return std::format("{:.1f}", snr); }

void MetopAhrptDisplay::Render(const MetopAhrptStatus& status, RecordingStatus::State recording)
{
	RenderSnr(status.readings);
	RenderHistory(status.readings);
	RenderConstellation(status);
	RenderErrors(status.readings);
	bevel::Form::Caption(CountText(status, recording).c_str());
}

void MetopAhrptDisplay::RenderSnr(const MetopAhrptReadings& readings)
{
	const bevel::Palette& colors = bevel::GetStyle().colors;
	const ImVec2 origin = ImGui::GetCursorScreenPos();
	const float height = ScaledToPixels(kSnrRowHeight);
	const std::string number = readings.hasSignal ? SnrText(readings.snr) : "–";

	const float bodySize = bevel::GetStyle().fonts.bodySize;
	const float space = ImGui::CalcTextSize(" ").x;
	ImGui::PushFont(bevel::GetStyle().fonts.regular, kSnrFontSize);
	const float numberWidth = ImGui::CalcTextSize(number.c_str()).x;
	TextAtPlace(ImVec2(origin.x, origin.y + ScaledToPixels(kSnrTop)),
		IsTooWeak(readings) ? colors.warn : colors.text, number.c_str());
	ImGui::PopFont();
	// On the same baseline
	const float unitTop = kSnrTop + kBaseline * (kSnrFontSize - bodySize);
	TextAtPlace(ImVec2(origin.x + std::ceil(numberWidth + space), origin.y + ScaledToPixels(unitTop)),
		colors.mutedText, "dB");

	const float meterTop = std::floor((height - bevel::Bevel::FieldHeight()) / 2);
	ImGui::SetCursorScreenPos(ImVec2(origin.x + ScaledToPixels(kSnrMeterLeft), origin.y + meterTop));
	ImGui::SetNextItemWidth(-FLT_MIN);
	RenderQuality(_snrMeter, readings.snr / kHighestSnr, readings);
	ImGui::SetCursorScreenPos(origin);
	ImGui::Dummy(ImVec2(ImGui::GetContentRegionAvail().x, height));
}

// The area for a graph inside a well at the cursor. Empty if nobody can see it.
static ImRect RenderPlotWell(ImVec2 size)
{
	const ImVec2 origin = ImGui::GetCursorScreenPos();
	ImGui::Dummy(size);
	if (!ImGui::IsItemVisible())
		return {};
	ImRect well(origin, origin + size);
	bevel::Bevel::DrawWell(ImGui::GetWindowDrawList(), well, bevel::WellKind::Field);
	well.Expand(-bevel::Bevel::EdgeWidth());
	return well;
}

void MetopAhrptDisplay::RenderHistory(const MetopAhrptReadings& readings)
{
	const ImRect area = RenderPlotWell(ImVec2(ImGui::GetContentRegionAvail().x, ScaledToPixels(kHistoryHeight)));
	if (area.GetWidth() <= 0)
		return;
	ImDrawList* const draw = ImGui::GetWindowDrawList();
	draw->PushClipRect(area.Min, area.Max, true);
	const std::array<const char*, 2> kLabels = {"5 min", "10 min"};
	std::array<float, 2> labelLefts{};
	for (size_t index = 0; index < kLabels.size(); ++index)
	{
		const float x = std::floor(area.Min.x + area.GetWidth() * static_cast<float>(index + 1) / 3);
		draw->AddRectFilled(ImVec2(x, area.Min.y), ImVec2(x + bevel::Bevel::EdgeWidth(), area.Max.y), PlotGridColor());
		labelLefts[index] = x + ScaledToPixels(kMinutesLabelOffset.x);
	}
	DrawHistory(draw, area, readings);
	ImGui::PushFont(bevel::GetStyle().fonts.regular, bevel::GetStyle().fonts.captionSize);
	for (size_t index = 0; index < kLabels.size(); ++index)
		draw->AddText(ImVec2(labelLefts[index], area.Min.y + ScaledToPixels(kMinutesLabelOffset.y)),
			bevel::GetStyle().colors.mutedText, kLabels[index]);
	ImGui::PopFont();
	draw->PopClipRect();
}

void MetopAhrptDisplay::DrawHistory(ImDrawList* draw, const ImRect& area, const MetopAhrptReadings& readings)
{
	const float padding = ScaledToPixels(kHistoryPadding);
	const auto xOf = [&area](size_t second)
	{
		return area.Min.x + area.GetWidth() * static_cast<float>(second) / MetopAhrptReadings::kMostSeconds;
	};
	const auto yOf = [&area, padding](float snr)
	{
		const float share = std::clamp(snr / kHighestSnr, 0.0f, 1.0f);
		return area.Max.y - padding - share * (area.GetHeight() - 2 * padding);
	};
	const auto drawLine = [this, draw, &area]
	{
		DrawTrace(draw, _line, area.Max.y);
		_line.clear();
	};

	const std::span<const MetopAhrptReadings::Second> history = std::span(readings.history).first(readings.seconds);
	_line.clear();
	for (size_t second = 0; second < history.size(); ++second)
	{
		if (history[second].hasSignal)
			_line.emplace_back(xOf(second), yOf(history[second].snr));
		else if (!_line.empty())
			drawLine();
	}
	if (!_line.empty())
		drawLine();
	DrawDashedLine(draw, ImVec2(area.Min.x, std::floor(yOf(kLeastSnr))), area.GetWidth(), false,
		bevel::GetStyle().colors.mutedText);

	const float barWidth = ScaledToPixels(kLostBarWidth);
	for (size_t second = 0; second < history.size(); ++second)
	{
		if (history[second].lost <= 0)
			continue;
		const float left = std::round(xOf(second) - barWidth / 2);
		const float height = padding + history[second].lost * kLostBarShare * area.GetHeight();
		draw->AddRectFilled(ImVec2(left, area.Max.y - height), ImVec2(left + barWidth, area.Max.y),
			bevel::GetStyle().colors.warn);
	}
}

void MetopAhrptDisplay::RenderConstellation(const MetopAhrptStatus& status)
{
	const MetopAhrptReadings& readings = status.readings;
	// Another run, or none. The symbols of the last one say nothing any more.
	if (!status.isRunning || readings.batchCount < _shownBatches)
	{
		_constellation->Clear();
		_shownBatches = 0;
	}
	if (status.isRunning)
	{
		constexpr uint32_t kBatches = MetopAhrptReadings::kBatches;
		_shownBatches = std::max(_shownBatches, readings.batchCount - std::min(readings.batchCount, kBatches));
		for (; _shownBatches < readings.batchCount; ++_shownBatches)
			_constellation->AddBatch(readings.symbols[_shownBatches % kBatches]);
	}

	const float side = ImGui::GetContentRegionAvail().x;
	const ImRect area = RenderPlotWell(ImVec2(side, side));
	if (area.GetWidth() <= 0)
		return;
	ImDrawList* const draw = ImGui::GetWindowDrawList();
	const ImVec2 centre = ImFloor(area.GetCenter());
	const float edge = bevel::Bevel::EdgeWidth();
	draw->AddRectFilled(ImVec2(centre.x, area.Min.y), ImVec2(centre.x + edge, area.Max.y), PlotGridColor());
	draw->AddRectFilled(ImVec2(area.Min.x, centre.y), ImVec2(area.Max.x, centre.y + edge), PlotGridColor());
	// The symbols are half way to the edges, so that there is as much room for noise outside as inside
	_constellation->Draw(area.Min, area.GetWidth(), 2.0f * MetopAhrptDecoder::kSymbolLevel, PlotTraceColor());
}

void MetopAhrptDisplay::RenderErrors(const MetopAhrptReadings& readings)
{
	const bevel::GreyedOut greyedOut(!readings.hasSignal, kNoSignalAlpha);
	const bool hasBits = readings.hasSignal && readings.receivedBits > 0;
	std::string bitText = "–";
	std::string byteText = bitText;
	float bitLevel = 0;
	float byteLevel = 0;
	if (hasBits)
	{
		// Without a wrong bit, it is less than one in all of them
		const double share = std::max(readings.wrongBits, 1) / static_cast<double>(readings.receivedBits);
		bitText = BitErrorText(share, readings.wrongBits == 0);
		bitLevel = (static_cast<float>(std::log10(share)) - kMostBitErrors) / (kFewestBitErrors - kMostBitErrors);
		byteText = std::format("{:.1f} / {:.0f}", readings.correctedBytes, kCorrectableBytes);
		byteLevel = 1 - readings.correctedBytes / kCorrectableBytes;
	}
	RenderErrorRow("BER", _bitErrorMeter, bitLevel, bitText, readings);
	RenderErrorRow("Reed-Sol.", _byteErrorMeter, byteLevel, byteText, readings);
}

// Filled while there is a signal, and shining while it is good enough
static void DrawLamp(ImDrawList* draw, ImVec2 centre, const MetopAhrptReadings& readings)
{
	const bevel::Palette& colors = bevel::GetStyle().colors;
	const float scale = bevel::DpiScale();
	const float radius = kLampDiameter / 2 * scale;
	if (!readings.hasSignal)
	{
		draw->AddCircle(centre, radius - 0.5f * scale, colors.mutedText, 0, scale);
		return;
	}
	if (!IsTooWeak(readings))
	{
		draw->AddCircleFilled(centre, radius + 3 * scale, bevel::WithAlpha(colors.accent, 0.12f));
		draw->AddCircleFilled(centre, radius + 1.5f * scale, bevel::WithAlpha(colors.accent, 0.25f));
	}
	draw->AddCircleFilled(centre, radius, IsTooWeak(readings) ? colors.warn : colors.accent);
}

void MetopAhrptDisplay::RenderErrorRow(const char* label, bevel::LevelMeter& meter, float level,
	const std::string& text, const MetopAhrptReadings& readings) const
{
	const bevel::Palette& colors = bevel::GetStyle().colors;
	const ImVec2 origin = ImGui::GetCursorScreenPos();
	const float right = origin.x + ImGui::GetContentRegionAvail().x;
	const float height = bevel::Bevel::FieldHeight();
	const float lampRadius = kLampDiameter / 2 * bevel::DpiScale();
	DrawLamp(ImGui::GetWindowDrawList(), ImVec2(origin.x + lampRadius, origin.y + height / 2), readings);

	ImGui::SetCursorPosX(ImGui::GetCursorPosX() + ScaledToPixels(kErrorLabelLeft));
	bevel::Form::Row(label, kErrorMeterColumn);
	ImGui::SetNextItemWidth(-ScaledToPixels(kErrorTextWidth));
	RenderQuality(meter, level, readings);

	const bevel::Fonts& fonts = bevel::GetStyle().fonts;
	ImGui::PushFont(fonts.regular, fonts.smallSize);
	const float textLeft = right - std::ceil(ImGui::CalcTextSize(text.c_str()).x);
	TextAtPlace(ImVec2(textLeft, origin.y + std::floor((height - ImGui::GetFontSize()) / 2)),
		!readings.hasSignal ? colors.mutedText : IsTooWeak(readings) ? colors.warn : colors.text, text.c_str());
	ImGui::PopFont();
	ImGui::SetCursorScreenPos(origin);
	ImGui::Dummy(ImVec2(right - origin.x, height));
}

} // namespace modules
