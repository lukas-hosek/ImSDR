// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek

// Whether the picture stays right while only its new rows are drawn. tests/test_waterfall.py checks the picture itself.

#include "gpu/Device.hpp"
#include "gpu/Instance.hpp"
#include "gpu/Waterfall.hpp"
#include "support/ImageReader.hpp"
#include "support/Test.hpp"

#include <cmath>
#include <numeric>
#include <random>

namespace gpu
{

class WaterfallTester final
{
public:
	WaterfallTester() { std::iota(view.colors.begin(), view.colors.end(), 0u); }

	void AddLine()
	{
		SpectrumLine line{.range = range, .power = std::vector<float>(size)};
		std::uniform_real_distribution<float> decibels(-130, -10);
		for (float& power : line.power)
			power = std::pow(10.0f, decibels(random) / 10);
		waterfall.AddLine(line);
		redrawn.AddLine(line);
	}

	// The picture is the same as one that is drawn from nothing
	[[nodiscard]] bool IsRight()
	{
		waterfall.Draw(view, image);
		WaterfallView otherView = view;
		otherView.minDb -= 1;
		redrawn.Draw(otherView, otherImage);
		redrawn.Draw(view, otherImage);
		const VkExtent2D extent{view.width, view.height};
		return tests::ReadImage(device, image, extent) == tests::ReadImage(device, otherImage, extent);
	}

	int Random(int count) { return std::uniform_int_distribution(0, count - 1)(random); }

	const Instance instance{{}, true};
	const Device device{instance};
	const Image image{device, {130, 40}};
	const Image otherImage{device, {130, 40}};
	Waterfall waterfall{device};
	Waterfall redrawn{device};
	WaterfallView view{
		.width = 100, .height = 30, .lowestFrequency = -1e6, .highestFrequency = 1e6, .background = 0xffffffff};
	SpectrumRange range{.sampleRate = 2e6};
	size_t size = 1024;
	std::mt19937 random{1};
};

TEST(WaterfallDrawnAfterEveryLine)
{
	WaterfallTester tester;
	CHECK(tester.IsRight());
	// Twice as many as the picture has rows
	for (int line = 0; line < 60; ++line)
	{
		tester.AddLine();
		CHECK(tester.IsRight());
	}
}

TEST(WaterfallDrawnAfterAnything)
{
	WaterfallTester tester;
	for (int step = 0; step < 400; ++step)
	{
		switch (tester.Random(12))
		{
		case 0:
			tester.waterfall.Clear();
			tester.redrawn.Clear();
			break;
		case 1:
		{
			const int lines = 1 + tester.Random(3);
			tester.waterfall.SetLinesPerRow(lines);
			tester.redrawn.SetLinesPerRow(lines);
			break;
		}
		case 2:
		{
			const double offset = tester.Random(3) * 1e5;
			tester.waterfall.SetFrequencyOffset(offset);
			tester.redrawn.SetFrequencyOffset(offset);
			break;
		}
		case 3:
			tester.view.width = 60 + static_cast<uint32_t>(tester.Random(71));
			tester.view.height = 5 + static_cast<uint32_t>(tester.Random(36));
			break;
		case 4:
			tester.view.lowestFrequency = -1e6 + tester.Random(5) * 1e5;
			break;
		case 5:
			tester.range.centerFrequency = tester.Random(3) * 2e5;
			break;
		case 6:
			tester.size = 1024u << tester.Random(4);
			break;
		default:
			// Some at once, now and then more than the picture has rows
			for (int line = tester.Random(tester.Random(8) == 0 ? 50 : 4); line >= 0; --line)
				tester.AddLine();
		}
		CHECK(tester.IsRight());
	}
}

} // namespace gpu
