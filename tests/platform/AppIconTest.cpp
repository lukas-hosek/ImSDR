// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "platform/AppIcon.hpp"
#include "support/Test.hpp"

#include <array>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <string>

using IconPixel = std::array<int, 4>;

// The pixel under a point of the icon's square
static IconPixel AppIconPixelAt(const std::vector<uint8_t>& pixels, int size, float x, float y)
{
	const float pixelsPerUnit = static_cast<float>(size) / platform::kAppIconUnits;
	const size_t column = static_cast<size_t>(x * pixelsPerUnit);
	const size_t row = static_cast<size_t>(y * pixelsPerUnit);
	const size_t at = (row * static_cast<size_t>(size) + column) * 4;
	return {pixels[at], pixels[at + 1], pixels[at + 2], pixels[at + 3]};
}

TEST(AppIconIsAWhitePeakOnABlueBaseline)
{
	constexpr IconPixel kWhite{0xe6, 0xea, 0xf2, 255};
	constexpr IconPixel kBlue{0x60, 0xa5, 0xfa, 255};
	constexpr IconPixel kClear{0, 0, 0, 0};
	for (const int size : {32, 64, 128})
	{
		const std::vector<uint8_t> pixels = platform::RenderAppIcon(size);
		CHECK_EQUAL(pixels.size(), static_cast<size_t>(size * size * 4));
		CHECK(AppIconPixelAt(pixels, size, 6, 24) == kWhite);
		CHECK(AppIconPixelAt(pixels, size, 16, 6) == kWhite);
		CHECK(AppIconPixelAt(pixels, size, 16, 28.5f) == kBlue);
		// No background, nothing under the peak, and room between it and the baseline
		CHECK(AppIconPixelAt(pixels, size, 0, 0) == kClear);
		CHECK(AppIconPixelAt(pixels, size, 16, 16) == kClear);
		CHECK(AppIconPixelAt(pixels, size, 6, 26.5f) == kClear);
	}

	// Smooth edges, also at the smallest size
	const std::vector<uint8_t> small = platform::RenderAppIcon(16);
	int partlyCovered = 0;
	for (size_t at = 3; at < small.size(); at += 4)
		partlyCovered += small[at] > 0 && small[at] < 255 ? 1 : 0;
	CHECK(partlyCovered > 10);
}

// The launcher shows the SVG, the window the pixels
TEST(AppIconSvgDrawsTheSameStrokes)
{
	std::ifstream file(std::filesystem::path(IMSDR_DATA_DIR) / "imsdr.svg", std::ios::binary);
	CHECK(file.is_open());
	const std::string svg{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
	size_t previous = 0;
	for (const platform::IconStroke& stroke : platform::AppIconStrokes())
	{
		std::string path;
		for (const platform::IconPoint& point : stroke.points)
			path += std::format("{}{} {}", path.empty() ? "M" : " L", point.x, point.y);
		const std::string expected = std::format(
			R"(<path d="{}" fill="none" stroke="#{:06x}" stroke-width="{}")", path, stroke.color, stroke.width);
		const size_t found = svg.find(expected);
		CHECK(found != std::string::npos);
		CHECK(found >= previous);
		previous = found;
	}
}
