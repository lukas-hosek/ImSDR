// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#pragma once
#include <array>
#include <cstdint>
#include <imgui.h>
#include <imgui_internal.h>
#include <optional>
#include <string>
#include <string_view>

namespace bevel
{

enum class DialState
{
	Normal,
	// Can't be changed at the moment: a padlock stands beside the label, and the digits are muted
	Locked,
	// There is nothing to change: greyed out
	Disabled,
	// There is no frequency to show: greyed out, with dashes for the digits
	Empty,
};

// A frequency in Hz as eleven digits in a well, up to 99.999 GHz. The mouse wheel over a digit steps it, with a carry
// into the next ones. A right click sets it and all digits after it to zero, unless nothing but zeros would be left.
// A click lets the user type a number instead: Enter takes it, Esc or a click elsewhere doesn't.
class FrequencyDial
{
public:
	// id must be unique within the window. The label stands in front of the digits and says what they tune.
	explicit FrequencyDial(std::string id, std::string label = "") : _id(std::move(id)), _label(std::move(label)) {}

	// For a dial that tunes one of several things
	void SetLabel(std::string label) { _label = std::move(label); }

	// The well's height and the size of the digits, in px at 1x scale. By default they fit a KeyGroup in a 15 px font.
	void SetSize(float height, float digitSize) noexcept;

	// At the cursor. Returns true when the user changed hz; what they enter stops at minHz and maxHz. A minus sign has
	// room down to -9.999 GHz.
	bool Render(int64_t& hz, int64_t minHz, int64_t maxHz, DialState state = DialState::Normal);

	// As of the last Render, for a tooltip
	[[nodiscard]] bool IsHovered() const noexcept { return _isHovered; }

	// What the user may type: a number in MHz, or one that ends with k, M or G, such as "145.5", "7074k" or "1.2 GHz".
	// No value if the text is something else.
	[[nodiscard]] static std::optional<int64_t> Parse(std::string_view text);

private:
	// Where everything is, in screen px
	struct Layout
	{
		ImRect well;
		float labelLeft;
		float lockLeft;
		float digitsLeft;
		// Of the digits and of the points between them
		float placeWidth;
		float digitsRight;
	};

	[[nodiscard]] Layout CalculateLayout(ImVec2 origin, DialState state) const;
	// The place of the digit at index, counted from the left. Points have places of their own.
	[[nodiscard]] static ImRect DigitRect(const Layout& layout, int index);
	// The index of the digit under the mouse, or -1
	[[nodiscard]] static int DigitUnderMouse(const Layout& layout);

	void DrawLabel(ImDrawList* draw, const Layout& layout, DialState state) const;
	void DrawDigits(ImDrawList* draw, const Layout& layout, int64_t hz, DialState state) const;
	static void DrawHotDigit(ImDrawList* draw, const ImRect& digit);
	static void DrawUnit(ImDrawList* draw, const Layout& layout, const char* unit, DialState state);

	void RenderWheel(int64_t& hz, int64_t minHz, int64_t maxHz);
	void ZeroFromHoveredDigit(int64_t& hz, int64_t minHz, int64_t maxHz) const;
	void RenderEditor(const Layout& layout, int64_t& hz, int64_t minHz, int64_t maxHz);
	void StartEditing(int64_t hz);

	std::string _id;
	std::string _label;
	float _height{27.0f};
	float _digitSize{17.0f};

	bool _isHovered{false};
	int _hoveredDigit{-1};
	// Touchpads send parts of a notch
	float _wheelRest{0.0f};

	bool _isEditing{false};
	// Until the text field has the keyboard
	bool _isEditorNew{false};
	std::array<char, 24> _text{};
};

} // namespace bevel
