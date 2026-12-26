// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "support/ImGuiTester.hpp"
#include "support/Test.hpp"
#include "ui/BandOverlay.hpp"

#include <utility>
#include <vector>

namespace ui
{

// 200 Hz for each pixel, 100 MHz in the middle
struct BandOverlayTester
{
	BandOverlayTester()
	{
		markers.push_back({.band = {.center = 100e6, .lowEdge = -6'250, .highEdge = 6'250}, .tag = "1 · NFM · 100.000",
			.snapStep = 1'000, .isSelected = true, .canSetEdges = true});
		markers.push_back({.band = {.center = 100.06e6, .lowEdge = -5'000, .highEdge = 5'000},
			.tag = "2 · AM · 100.060", .snapStep = 5'000});
	}

	// What the app does with the actions
	void Apply(const BandAction& action)
	{
		BandMarker& marker = markers.at(action.marker);
		switch (action.kind)
		{
		case BandAction::Kind::Select:
			for (BandMarker& other : markers)
				other.isSelected = &other == &marker;
			break;
		case BandAction::Kind::Move:
		case BandAction::Kind::Tune:
			marker.band.center = action.center;
			break;
		case BandAction::Kind::SetEdge:
			(action.edge == modules::BandEdge::Low ? marker.band.lowEdge : marker.band.highEdge) = action.offset;
			break;
		}
	}

	std::vector<BandMarker> markers;
	std::vector<BandAction> actions;
	modules::FrequencyRange visible{99.9e6, 100.1e6};
	bool hasButton = false;
	bool opensPopup = false;
	BandOverlay overlay;
	test::ImGuiTester gui{[this]
	{
		// Something drawn before, under the bands
		if (hasButton)
		{
			ImGui::SetCursorScreenPos({490, 100});
			ImGui::InvisibleButton("below", {20, 20});
		}
		if (std::exchange(opensPopup, false))
			ImGui::OpenPopup("popup");
		ImGui::SetNextWindowPos({700, 10});
		if (ImGui::BeginPopup("popup"))
		{
			ImGui::TextUnformatted("popup");
			ImGui::EndPopup();
		}
		const FrequencyAxis axis(visible, 0, 1000);
		if (const std::optional<BandAction> action =
				overlay.Render(ImRect(0, 0, 1000, 300), ImRect(0, 320, 1000, 600), axis, markers))
		{
			actions.push_back(*action);
			Apply(*action);
		}
	}};
};

TEST(BandsAreSelectedByTheirCenterLineOrTag)
{
	BandOverlayTester tester;
	tester.gui.Click({803, 200});
	CHECK_EQUAL(tester.actions.size(), 1u);
	CHECK(!tester.actions.empty() && tester.actions[0].kind == BandAction::Kind::Select);
	CHECK(!tester.actions.empty() && tester.actions[0].marker == 1);
	CHECK(tester.markers[1].isSelected && !tester.markers[0].isSelected);
	CHECK_EQUAL(tester.markers[1].band.center, 100.06e6);

	// The tag lies at the top, and is wider than the line
	tester.gui.Click({530, 15});
	CHECK_EQUAL(tester.actions.size(), 2u);
	CHECK(tester.markers[0].isSelected);
}

TEST(ClickBesideTheBandsTunesTheSelectedOne)
{
	BandOverlayTester tester;
	// 100.0304 MHz, on a grid of 1 kHz
	tester.gui.Click({652, 200});
	CHECK_EQUAL(tester.actions.size(), 1u);
	CHECK(!tester.actions.empty() && tester.actions[0].kind == BandAction::Kind::Tune);
	CHECK_EQUAL(tester.markers[0].band.center, 100.03e6);
	// In the passband of another one, beside its centre line
	tester.gui.Click({815, 200});
	CHECK_EQUAL(tester.markers[0].band.center, 100.063e6);
	// In the waterfall also on the line of another one, which has a grid of 5 kHz
	tester.gui.Click({800, 400});
	CHECK_EQUAL(tester.markers[0].band.center, 100.06e6);
	tester.markers[0].isSelected = false;
	tester.markers[1].isSelected = true;
	tester.gui.Click({609, 400});
	CHECK_EQUAL(tester.markers[1].band.center, 100.02e6);
	CHECK_EQUAL(tester.markers[0].band.center, 100.06e6);
	CHECK_EQUAL(tester.actions.size(), 4u);

	// Between the spectrum and the waterfall, with the other buttons, or where nothing can be tuned
	tester.gui.Click({300, 310});
	tester.gui.MoveTo({300, 200});
	tester.gui.Press(ImGuiMouseButton_Right);
	tester.gui.Release(ImGuiMouseButton_Right);
	tester.markers[1].canMove = false;
	tester.gui.Click({310, 200});
	tester.markers[1].canMove = true;
	tester.markers[1].isSelected = false;
	tester.gui.Click({320, 200});
	CHECK_EQUAL(tester.actions.size(), 4u);
}

TEST(OnlyASingleClickTunes)
{
	BandOverlayTester tester;
	tester.gui.MoveTo({650, 400});
	tester.gui.Press();
	tester.gui.Frame();
	CHECK(tester.actions.empty());
	// A hand that shakes
	tester.gui.MoveTo({655, 400});
	tester.gui.Release();
	CHECK_EQUAL(tester.actions.size(), 1u);
	CHECK_EQUAL(tester.markers[0].band.center, 100.031e6);

	// The second one of a double click
	tester.gui.Click({300, 400});
	tester.gui.Click({300, 400});
	CHECK_EQUAL(tester.actions.size(), 2u);
	for (int frame = 0; frame < 30; ++frame)
		tester.gui.Frame();
	tester.gui.Click({300, 400});
	CHECK_EQUAL(tester.actions.size(), 3u);

	// A drag, even if it comes back or ends on a band
	for (const float farthest : {390.0f, 803.0f})
	{
		tester.gui.MoveTo({400, 200});
		tester.gui.Press();
		tester.gui.MoveTo({farthest, 200});
		if (farthest < 400)
			tester.gui.MoveTo({400, 200});
		tester.gui.Release();
	}
	CHECK_EQUAL(tester.actions.size(), 3u);
	CHECK(tester.markers[0].isSelected);
}

TEST(ClickThatClosesAPopupDoesNotTune)
{
	BandOverlayTester tester;
	tester.opensPopup = true;
	tester.gui.Frame();
	tester.gui.Frame();
	tester.gui.Click({300, 400});
	CHECK(tester.actions.empty());
	tester.gui.Click({320, 400});
	CHECK_EQUAL(tester.actions.size(), 1u);
}

TEST(ClickOnlySelects)
{
	BandOverlayTester tester;
	// Off its grid, as after tuning it with the dial
	tester.markers[1].band.center = 100.0604e6;
	tester.gui.MoveTo({803, 200});
	tester.gui.Press();
	for (int frame = 0; frame < 5; ++frame)
		tester.gui.Frame();
	// A hand that shakes
	tester.gui.MoveTo({806, 200});
	tester.gui.Release();
	CHECK_EQUAL(tester.actions.size(), 1u);
	CHECK(tester.markers[1].isSelected);
	CHECK_EQUAL(tester.markers[1].band.center, 100.0604e6);
	// Also its edge
	tester.markers[1].canSetEdges = true;
	tester.gui.MoveTo({827, 200});
	tester.gui.Press();
	tester.gui.Frame();
	tester.gui.Release();
	CHECK_EQUAL(tester.markers[1].band.highEdge, 5'000.0);
}

TEST(LockedBandIsOnlySelected)
{
	BandOverlayTester tester;
	tester.gui.MoveTo({803, 200});
	CHECK_EQUAL(ImGui::GetMouseCursor(), ImGuiMouseCursor_Hand);
	tester.markers[1].canMove = false;
	tester.gui.Frame();
	CHECK_EQUAL(ImGui::GetMouseCursor(), ImGuiMouseCursor_Arrow);
	tester.gui.Press();
	tester.gui.MoveTo({700, 200});
	tester.gui.MoveTo({600, 200});
	tester.gui.Release();
	CHECK(tester.markers[1].isSelected);
	CHECK_EQUAL(tester.actions.size(), 1u);
	CHECK_EQUAL(tester.markers[1].band.center, 100.06e6);
}

TEST(BandsAreDraggedOnTheirGrid)
{
	BandOverlayTester tester;
	tester.gui.MoveTo({503, 200});
	tester.gui.Press();
	// 12 px are 2400 Hz, from where it was grabbed
	tester.gui.MoveTo({515, 200});
	CHECK_EQUAL(tester.markers[0].band.center, 100.002e6);
	tester.gui.MoveTo({516, 200});
	tester.gui.MoveTo({517, 200});
	CHECK_EQUAL(tester.markers[0].band.center, 100.003e6);
	// Over another band, and as far as the mouse goes, even off the spectrum
	tester.gui.MoveTo({803, 500});
	CHECK_EQUAL(tester.markers[0].band.center, 100.06e6);
	tester.gui.MoveTo({1203, 200});
	CHECK_EQUAL(tester.markers[0].band.center, 100.14e6);
	tester.gui.Release();
	const size_t count = tester.actions.size();
	tester.gui.MoveTo({600, 200});
	CHECK_EQUAL(tester.actions.size(), count);
	CHECK(tester.markers[0].isSelected);
	CHECK_EQUAL(tester.markers[1].band.center, 100.06e6);
}

TEST(GridOfAThirdOf25KhzMeetsEveryChannel)
{
	const BandMarker marker{.snapStep = 25e3 / 3};
	CHECK_NEAR(marker.Snapped(118.0085e6), 118e6 + 25e3 / 3, 1e-6);
	CHECK_NEAR(marker.Snapped(118.0160e6), 118e6 + 50e3 / 3, 1e-6);
	// No error builds up to the end of the band
	CHECK_NEAR(marker.Snapped(136.9760e6), 136.975e6, 1e-6);
}

TEST(DraggedBandRestsWithTheMouseWhileTheViewFollows)
{
	BandOverlayTester tester;
	tester.gui.MoveTo({503, 200});
	tester.gui.Press();
	tester.gui.MoveTo({1053, 200});
	CHECK_EQUAL(tester.markers[0].band.center, 100.11e6);
	tester.visible = {99.92e6, 100.12e6};
	const size_t count = tester.actions.size();
	for (int frame = 0; frame < 5; ++frame)
		tester.gui.Frame();
	CHECK_EQUAL(tester.actions.size(), count);
	tester.gui.MoveTo({1003, 200});
	CHECK_EQUAL(tester.markers[0].band.center, 100.1e6);
	tester.gui.Release();
}

TEST(BandEdgesAreDragged)
{
	BandOverlayTester tester;
	// The high edge lies at 531.25
	tester.gui.MoveTo({533, 200});
	tester.gui.Press();
	tester.gui.MoveTo({541, 200});
	CHECK(tester.actions.back().kind == BandAction::Kind::SetEdge);
	CHECK(tester.actions.back().edge == modules::BandEdge::High);
	CHECK_EQUAL(tester.markers[0].band.highEdge, 8'200.0);
	CHECK_EQUAL(tester.markers[0].band.lowEdge, -6'250.0);
	CHECK_EQUAL(tester.markers[0].band.center, 100e6);
	// Past the centre is for the module to limit
	tester.gui.MoveTo({450, 200});
	CHECK_EQUAL(tester.markers[0].band.highEdge, -10'000.0);
	tester.gui.Release();

	tester.markers[0].band.highEdge = 6'250;
	tester.gui.MoveTo({468, 200});
	tester.gui.Press();
	tester.gui.MoveTo({400, 200});
	CHECK(tester.actions.back().edge == modules::BandEdge::Low);
	CHECK_EQUAL(tester.markers[0].band.lowEdge, -20'000.0);
	tester.gui.Release();

	// Those of another band select it too, but only where it has them
	tester.gui.MoveTo({825, 200});
	tester.gui.Press();
	tester.gui.MoveTo({835, 200});
	tester.gui.Release();
	CHECK_EQUAL(tester.markers[1].band.highEdge, 5'000.0);
	CHECK(!tester.markers[1].isSelected);
	tester.markers[1].canSetEdges = true;
	tester.gui.MoveTo({825, 200});
	tester.gui.Press();
	tester.gui.MoveTo({835, 200});
	tester.gui.Release();
	CHECK_EQUAL(tester.markers[1].band.highEdge, 7'000.0);
	CHECK(tester.markers[1].isSelected);
	CHECK_EQUAL(tester.markers[1].band.center, 100.06e6);
}

TEST(SelectedBandLiesOnTop)
{
	BandOverlayTester tester;
	// 5 px apart, and drawn after the selected one
	tester.markers[1].band.center = 100.001e6;
	tester.gui.Click({503, 200});
	CHECK(!tester.actions.empty() && tester.actions.back().marker == 0);
	tester.markers[0].isSelected = false;
	tester.markers[1].isSelected = true;
	tester.gui.Click({503, 200});
	CHECK(!tester.actions.empty() && tester.actions.back().marker == 1);
}

TEST(BandsGiveWayToWhatIsHeld)
{
	BandOverlayTester tester;
	tester.hasButton = true;
	// Not even hovered
	tester.gui.MoveTo({500, 110});
	CHECK(ImGui::GetMouseCursor() == ImGuiMouseCursor_Arrow);
	// ImGui knows a frame later that the item is no longer hovered
	tester.gui.MoveTo({500, 200});
	tester.gui.Frame();
	CHECK(ImGui::GetMouseCursor() == ImGuiMouseCursor_Hand);
	tester.gui.MoveTo({531, 200});
	CHECK(ImGui::GetMouseCursor() == ImGuiMouseCursor_ResizeEW);
	tester.gui.Click({500, 110});
	CHECK(tester.actions.empty());
	tester.gui.Click({500, 200});
	CHECK_EQUAL(tester.actions.size(), 1u);
	// The right button is for the SDR
	tester.markers[0].isSelected = false;
	tester.gui.MoveTo({500, 200});
	tester.gui.Press(ImGuiMouseButton_Right);
	tester.gui.MoveTo({520, 200});
	tester.gui.Release(ImGuiMouseButton_Right);
	CHECK_EQUAL(tester.actions.size(), 1u);
	CHECK_EQUAL(tester.markers[0].band.center, 100e6);
}

} // namespace ui
