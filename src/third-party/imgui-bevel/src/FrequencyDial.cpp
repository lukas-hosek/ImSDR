// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#include "imgui_bevel/FrequencyDial.hpp"
#include "imgui_bevel/Bevel.hpp"
#include "imgui_bevel/Style.hpp"
#include <algorithm>
#include <cctype>
#include <cfloat>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <utility>

namespace bevel
{

namespace
{

// Layout in px at 1x scale, from the design
constexpr float kPaddingX = 8.0f;
constexpr float kLabelSize = 10.0f;
constexpr float kLabelGap = 8.0f;
constexpr float kLockGap = 5.0f;
constexpr float kUnitSize = 11.0f;
constexpr float kUnitGap = 6.0f;
// Either side of a digit
constexpr float kDigitPadding = 1.0f;
constexpr float kHotRounding = 3.0f;
constexpr float kHotAlpha = 0.22f;
constexpr ImVec2 kArrowSize{7.0f, 3.0f};
// Between a digit and its arrows
constexpr float kArrowGap = 1.0f;

// GG.MMM.kkk.hhh
constexpr int kDigitCount = 11;
constexpr int kPlaceCount = 14;
// Zeros in front of this one are dimmed, if nothing but zeros is in front of them
constexpr int kAlwaysLitDigit = 5;

constexpr double kMega = 1e6;

float Scaled(float px) { return std::round(px * DpiScale()); }

bool IsGreyedOut(DialState state) { return state == DialState::Disabled || state == DialState::Empty; }

int64_t StepOf(int digit)
{
	int64_t step = 1;
	for (int i = digit; i < kDigitCount - 1; ++i)
		step *= 10;
	return step;
}

// Two digits stand in front of the first point, then three between each two
bool IsAfterPoint(int digit) { return digit > 0 && (digit + 1) % 3 == 0; }
int PlaceOf(int digit) { return digit + (digit + 1) / 3; }

void PushLabelFont()
{
	const Fonts& fonts = GetStyle().fonts;
	ImGui::PushFont(fonts.semiBold != nullptr ? fonts.semiBold : fonts.regular, kLabelSize);
}

// In the current font. CalcTextSize() rounds up, which would add up over the places.
float DigitWidth() { return ImGui::GetFont()->CalcTextSizeA(ImGui::GetFontSize(), FLT_MAX, 0.0f, "0").x; }

// The top of something in the middle of the well
float CentredTop(const ImRect& well, float height) { return std::floor(well.GetCenter().y - height * 0.5f); }

} // namespace

void FrequencyDial::SetSize(float height, float digitSize) noexcept
{
	_height = height;
	_digitSize = digitSize;
}

FrequencyDial::Layout FrequencyDial::CalculateLayout(ImVec2 origin, DialState state) const
{
	const Fonts& fonts = GetStyle().fonts;
	Layout layout{};
	float x = origin.x + Bevel::EdgeWidth() + Scaled(kPaddingX);
	layout.labelLeft = x;
	if (!_label.empty())
	{
		PushLabelFont();
		x += std::ceil(ImGui::CalcTextSize(_label.c_str()).x);
		ImGui::PopFont();
		layout.lockLeft = x + Scaled(kLockGap);
		if (state == DialState::Locked)
			x = layout.lockLeft + Bevel::PadlockSize();
		x += Scaled(kLabelGap);
	}
	layout.digitsLeft = x;
	ImGui::PushFont(fonts.regular, _digitSize);
	layout.placeWidth = std::round(DigitWidth() + 2.0f * kDigitPadding * DpiScale());
	ImGui::PopFont();
	layout.digitsRight = x + layout.placeWidth * static_cast<float>(kPlaceCount);
	ImGui::PushFont(fonts.regular, kUnitSize);
	x = layout.digitsRight + Scaled(kUnitGap) + std::ceil(ImGui::CalcTextSize("Hz").x);
	ImGui::PopFont();
	x += Scaled(kPaddingX) + Bevel::EdgeWidth();
	layout.well = ImRect(origin, ImVec2(x, origin.y + Scaled(_height)));
	return layout;
}

ImRect FrequencyDial::DigitRect(const Layout& layout, int index)
{
	float left = layout.digitsLeft + layout.placeWidth * static_cast<float>(PlaceOf(index));
	float top = CentredTop(layout.well, ImGui::GetFontSize());
	return ImRect(left, top, left + layout.placeWidth, top + ImGui::GetFontSize());
}

int FrequencyDial::DigitUnderMouse(const Layout& layout)
{
	float x = ImGui::GetIO().MousePos.x;
	for (int index = 0; index < kDigitCount; ++index)
	{
		// The whole height of the well counts
		ImRect digit = DigitRect(layout, index);
		if (x >= digit.Min.x && x < digit.Max.x)
			return index;
	}
	return -1;
}

bool FrequencyDial::Render(int64_t& hz, int64_t minHz, int64_t maxHz, DialState state)
{
	_isHovered = false;
	int lastHoveredDigit = std::exchange(_hoveredDigit, -1);
	ImGuiWindow* window = ImGui::GetCurrentWindow();
	if (window->SkipItems)
		return false;

	int64_t lastHz = hz;
	ImVec2 origin = ImGui::GetCursorScreenPos();
	Layout layout = CalculateLayout(origin, state);
	Bevel::DrawWell(window->DrawList, layout.well, WellKind::Field);
	DrawLabel(window->DrawList, layout, state);

	ImGui::PushID(_id.c_str());
	if (state != DialState::Normal)
		_isEditing = false;
	bool wasEditing = _isEditing;
	if (_isEditing)
	{
		RenderEditor(layout, hz, minHz, maxHz);
		DrawUnit(window->DrawList, layout, "MHz", state);
		ImGui::SetCursorScreenPos(origin);
	}

	// Last, so that the dial is one widget for what comes after it, whatever is inside
	ImGuiID id = ImGui::GetID("dial");
	ImGui::ItemSize(layout.well);
	if (ImGui::ItemAdd(layout.well, id) && !wasEditing)
	{
		bool held = false;
		bool pressed = ImGui::ButtonBehavior(layout.well, id, &_isHovered, &held);
		if (_isHovered && state == DialState::Normal)
			_hoveredDigit = DigitUnderMouse(layout);
		if (_hoveredDigit != lastHoveredDigit)
			_wheelRest = 0.0f;
		if (_hoveredDigit >= 0)
		{
			RenderWheel(hz, minHz, maxHz);
			if (ImGui::IsMouseClicked(ImGuiMouseButton_Right))
				ZeroFromHoveredDigit(hz, minHz, maxHz);
		}
		if (pressed && state == DialState::Normal)
			StartEditing(hz);
		DrawDigits(window->DrawList, layout, hz, state);
		DrawUnit(window->DrawList, layout, "Hz", state);
	}
	ImGui::PopID();
	if (hz == lastHz)
		return false;
	ImGui::MarkItemEdited(id);
	return true;
}

void FrequencyDial::RenderWheel(int64_t& hz, int64_t minHz, int64_t maxHz)
{
	// Any pointer would cover the digit, and the highlight shows where the mouse is
	ImGui::SetMouseCursor(ImGuiMouseCursor_None);
	// Nothing under the dial may scroll
	ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
	_wheelRest += ImGui::GetIO().MouseWheel;
	float steps = std::trunc(_wheelRest);
	_wheelRest -= steps;
	if (steps != 0.0f && minHz <= maxHz)
		hz = std::clamp(hz + static_cast<int64_t>(steps) * StepOf(_hoveredDigit), minHz, maxHz);
}

void FrequencyDial::ZeroFromHoveredDigit(int64_t& hz, int64_t minHz, int64_t maxHz) const
{
	int64_t rounded = hz - hz % (StepOf(_hoveredDigit) * 10);
	if (rounded != 0 && minHz <= maxHz)
		hz = std::clamp(rounded, minHz, maxHz);
}

void FrequencyDial::StartEditing(int64_t hz)
{
	_isEditing = true;
	_isEditorNew = true;
	std::snprintf(_text.data(), _text.size(), "%.6f", static_cast<double>(hz) / kMega);
	// 98.700000 is tedious to edit
	std::string_view text(_text.data());
	size_t length = text.find_last_not_of('0') + 1;
	if (text[length - 1] == '.')
		--length;
	_text[length] = '\0';
}

void FrequencyDial::RenderEditor(const Layout& layout, int64_t& hz, int64_t minHz, int64_t maxHz)
{
	ImGui::PushFont(GetStyle().fonts.regular, _digitSize);
	ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0.0f, 0.0f));
	ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
	ImGui::PushStyleColor(ImGuiCol_FrameBg, IM_COL32_BLACK_TRANS);
	ImGui::PushStyleColor(ImGuiCol_Text, GetStyle().colors.text);
	ImGui::SetCursorScreenPos(ImVec2(layout.digitsLeft, CentredTop(layout.well, ImGui::GetFontSize())));
	// One place less, because the unit is longer than that of the digits
	ImGui::SetNextItemWidth(layout.digitsRight - layout.placeWidth - layout.digitsLeft);
	if (_isEditorNew)
		ImGui::SetKeyboardFocusHere();
	bool isEntered = ImGui::InputText(
		"##text", _text.data(), _text.size(), ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
	if (ImGui::IsItemActive())
		_isEditorNew = false;
	else if (isEntered)
	{
		if (std::optional<int64_t> entered = Parse(_text.data()); entered && minHz <= maxHz)
		{
			hz = std::clamp(*entered, minHz, maxHz);
			_isEditing = false;
		}
		else
			// The user corrects it, or presses Esc
			_isEditorNew = true;
	}
	else if (!_isEditorNew)
		_isEditing = false;
	ImGui::PopStyleColor(2);
	ImGui::PopStyleVar(2);
	ImGui::PopFont();
}

std::optional<int64_t> FrequencyDial::Parse(std::string_view text)
{
	std::string compact;
	for (char character : text)
	{
		if (character != ' ')
			compact += character == ',' ? '.' : static_cast<char>(std::tolower(static_cast<unsigned char>(character)));
	}
	double number = 0;
	const char* last = compact.data() + compact.size();
	auto [end, error] = std::from_chars(compact.data(), last, number, std::chars_format::fixed);
	if (error != std::errc() || !std::isfinite(number))
		return std::nullopt;
	std::string_view unit(end, last);
	if (unit.ends_with("hz"))
		unit.remove_suffix(2);
	double scale = kMega;
	if (unit == "k")
		scale = 1e3;
	else if (unit == "g")
		scale = 1e9;
	else if (unit.empty() && compact.ends_with("hz"))
		scale = 1;
	else if (!unit.empty() && unit != "m")
		return std::nullopt;
	// More than any dial shows, and it would not fit into the result
	if (std::abs(number * scale) > 1e15)
		return std::nullopt;
	return std::llround(number * scale);
}

void FrequencyDial::DrawLabel(ImDrawList* draw, const Layout& layout, DialState state) const
{
	if (_label.empty())
		return;
	const Palette& colors = GetStyle().colors;
	PushLabelFont();
	draw->AddText(
		ImVec2(layout.labelLeft, CentredTop(layout.well, ImGui::GetFontSize())), colors.mutedText, _label.c_str());
	ImGui::PopFont();
	if (state == DialState::Locked)
	{
		ImVec2 centre(layout.lockLeft + Bevel::PadlockSize() * 0.5f, layout.well.GetCenter().y);
		Bevel::DrawPadlock(draw, centre, colors.valueText);
	}
}

void FrequencyDial::DrawDigits(ImDrawList* draw, const Layout& layout, int64_t hz, DialState state) const
{
	const Palette& colors = GetStyle().colors;
	float alpha = IsGreyedOut(state) ? kGreyedOutAlpha : 1.0f;
	ImU32 lit = WithAlpha(state == DialState::Locked ? colors.mutedText : colors.text, alpha);
	ImU32 dimmed = WithAlpha(colors.sliderTick, alpha);
	ImU32 point = WithAlpha(colors.mutedText, alpha);

	std::array<char, 24> text{};
	std::snprintf(text.data(), text.size(), "%0*lld", kDigitCount, static_cast<long long>(std::abs(hz)));
	int firstLit = 0;
	while (firstLit < kAlwaysLitDigit && text[static_cast<size_t>(firstLit)] == '0')
		++firstLit;

	ImGui::PushFont(GetStyle().fonts.regular, _digitSize);
	float padding = std::round((layout.placeWidth - DigitWidth()) * 0.5f);
	for (int index = 0; index < kDigitCount; ++index)
	{
		ImRect digit = DigitRect(layout, index);
		ImVec2 position = digit.Min + ImVec2(padding, 0.0f);
		const char* character = &text[static_cast<size_t>(index)];
		ImU32 color = index < firstLit ? dimmed : lit;
		if (state == DialState::Empty)
		{
			character = "-";
			color = dimmed;
		}
		else if (hz < 0 && index == firstLit - 1)
		{
			character = "-";
			color = lit;
		}
		if (index == _hoveredDigit)
		{
			DrawHotDigit(draw, digit);
			color = colors.accentTextHover;
		}
		draw->AddText(position, color, character, character + 1);
		if (IsAfterPoint(index))
			draw->AddText(position - ImVec2(layout.placeWidth, 0.0f), point, ".");
	}
	ImGui::PopFont();
}

void FrequencyDial::DrawHotDigit(ImDrawList* draw, const ImRect& digit)
{
	const Palette& colors = GetStyle().colors;
	draw->AddRectFilled(digit.Min, digit.Max, WithAlpha(colors.accent, kHotAlpha), Scaled(kHotRounding));
	float centre = digit.GetCenter().x;
	float halfWidth = kArrowSize.x * DpiScale() * 0.5f;
	float height = Scaled(kArrowSize.y);
	float bottom = digit.Min.y - Scaled(kArrowGap);
	draw->AddTriangleFilled(ImVec2(centre, bottom - height), ImVec2(centre + halfWidth, bottom),
		ImVec2(centre - halfWidth, bottom), colors.accentText);
	float top = digit.Max.y + Scaled(kArrowGap);
	draw->AddTriangleFilled(ImVec2(centre - halfWidth, top), ImVec2(centre + halfWidth, top),
		ImVec2(centre, top + height), colors.accentText);
}

void FrequencyDial::DrawUnit(ImDrawList* draw, const Layout& layout, const char* unit, DialState state)
{
	ImU32 color = WithAlpha(GetStyle().colors.mutedText, IsGreyedOut(state) ? kGreyedOutAlpha : 1.0f);
	ImGui::PushFont(GetStyle().fonts.regular, kUnitSize);
	float left = layout.well.Max.x - Bevel::EdgeWidth() - Scaled(kPaddingX) - std::ceil(ImGui::CalcTextSize(unit).x);
	draw->AddText(ImVec2(left, CentredTop(layout.well, ImGui::GetFontSize())), color, unit);
	ImGui::PopFont();
}

} // namespace bevel
