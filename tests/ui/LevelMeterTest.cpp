// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "support/ImGuiTester.hpp"
#include "support/Test.hpp"

#include <imgui_bevel/LevelMeter.hpp>
#include <optional>

constexpr float kMeterWidth = 202; // 200 between the edges

struct LevelMeterTester
{
	void Show(float newLevel, float newPeak)
	{
		level = newLevel;
		peak = newPeak;
		gui.Frame();
		peak = newLevel;
	}

	void Wait(double seconds)
	{
		for (double time = 0; time < seconds; time += ImGui::GetIO().DeltaTime)
			gui.Frame();
	}

	// The ends of a gradient are only almost in their colour
	static bool IsLike(ImU32 color, ImU32 other)
	{
		for (int shift = 0; shift < 32; shift += 8)
		{
			if (std::abs(static_cast<int>(color >> shift & 0xFF) - static_cast<int>(other >> shift & 0xFF)) > 8)
				return false;
		}
		return true;
	}

	// How far to the right something with this colour reaches: 1 is the whole meter
	std::optional<float> EndOf(ImU32 color) const
	{
		std::optional<float> end;
		for (const ImDrawList* const list : ImGui::GetDrawData()->CmdLists)
		{
			for (const ImDrawVert& vertex : list->VtxBuffer)
			{
				if (IsLike(vertex.col, color))
					end = std::max(end.value_or(0), (vertex.pos.x - left - 1) / (kMeterWidth - 2));
			}
		}
		return end;
	}

	std::optional<float> HeldPeak() const { return EndOf(bevel::GetStyle().colors.text); }
	bool IsWarning() const { return EndOf(bevel::GetStyle().colors.warn).has_value(); }

	bevel::LevelMeter meter;
	float level = 0;
	float peak = 0;
	// Set for a meter without a peak mark: whether it warns
	std::optional<bool> isWarningWithoutPeak;
	float left = 0;
	test::ImGuiTester gui{[this]
	{
		left = ImGui::GetCursorScreenPos().x;
		ImGui::SetNextItemWidth(kMeterWidth);
		if (isWarningWithoutPeak)
			meter.RenderWithoutPeak(level, *isWarningWithoutPeak);
		else
			meter.Render(level, peak);
	}};
};

TEST(LevelMeterShowsTheLevel)
{
	LevelMeterTester tester;
	const bevel::Palette& colors = bevel::GetStyle().colors;
	CHECK(!tester.EndOf(colors.grabHighlight));
	CHECK(!tester.HeldPeak());
	tester.Show(0.5f, 0.5f);
	CHECK_NEAR(tester.EndOf(colors.grabHighlight).value_or(0), 0.5, 0.01);
	tester.Show(0.25f, 0.25f);
	CHECK_NEAR(tester.EndOf(colors.grabHighlight).value_or(0), 0.25, 0.01);
	tester.Show(2, 0.25f);
	CHECK_NEAR(tester.EndOf(colors.grabHighlight).value_or(0), 1, 0.01);
}

TEST(LevelMeterHoldsThePeak)
{
	LevelMeterTester tester;
	tester.Show(0.1f, 0.8f);
	CHECK_NEAR(tester.HeldPeak().value_or(0), 0.8, 0.011);
	tester.Wait(0.7);
	CHECK_NEAR(tester.HeldPeak().value_or(0), 0.8, 0.011);
	// A lower one doesn't prolong it, a higher one replaces it at once
	tester.Show(0.1f, 0.7f);
	tester.Wait(0.25);
	CHECK(tester.HeldPeak().value_or(1) < 0.7);
	CHECK(tester.HeldPeak().value_or(0) > 0.5);
	tester.Show(0.1f, 0.9f);
	CHECK_NEAR(tester.HeldPeak().value_or(0), 0.9, 0.011);
	tester.Wait(2);
	CHECK_NEAR(tester.HeldPeak().value_or(0), 0.1, 0.011);
	tester.Show(0, 0);
	tester.Wait(2);
	CHECK(!tester.HeldPeak());
}

TEST(LevelMeterWarnsWhileThePeakIsAtFullScale)
{
	LevelMeterTester tester;
	tester.Show(0.5f, 0.99f);
	CHECK(!tester.IsWarning());
	tester.Show(0.5f, 1.2f);
	CHECK(tester.IsWarning());
	CHECK_NEAR(tester.EndOf(bevel::GetStyle().colors.warn).value_or(0), 1, 0.001);
	tester.Wait(0.7);
	CHECK(tester.IsWarning());
	tester.Wait(0.1);
	CHECK(!tester.IsWarning());
}

TEST(LevelMeterWithoutAPeakWarnsWhenItIsTold)
{
	LevelMeterTester tester;
	const bevel::Palette& colors = bevel::GetStyle().colors;
	tester.isWarningWithoutPeak = false;
	tester.Show(1, 1);
	CHECK_NEAR(tester.EndOf(colors.grabHighlight).value_or(0), 1, 0.01);
	CHECK(!tester.HeldPeak());
	CHECK(!tester.IsWarning());
	tester.isWarningWithoutPeak = true;
	tester.Show(0.5f, 0.5f);
	CHECK_NEAR(tester.EndOf(colors.warn).value_or(0), 0.5, 0.01);
	CHECK(!tester.HeldPeak());
}
