// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "platform/AppIcon.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace platform
{

constexpr std::array<IconPoint, 7> kAppIconPeak{{{3, 24}, {9, 24}, {12, 19}, {16, 5}, {20, 19}, {23, 24}, {29, 24}}};
constexpr std::array<IconPoint, 2> kAppIconBaseline{{{3, 28.5f}, {29, 28.5f}}};
constexpr std::array<IconStroke, 2> kAppIconStrokes{{
	{kAppIconPeak, 2.4f, 0xe6eaf2},
	{kAppIconBaseline, 2.2f, 0x60a5fa},
}};

// A colour whose alpha it isn't multiplied with, each part from 0 to 1
struct IconColor
{
	float red = 0;
	float green = 0;
	float blue = 0;
	float alpha = 0;
};

static float DistanceToIconSegment(IconPoint point, IconPoint start, IconPoint end)
{
	const float dx = end.x - start.x;
	const float dy = end.y - start.y;
	const float lengthSquared = dx * dx + dy * dy;
	const float along = lengthSquared > 0 ? ((point.x - start.x) * dx + (point.y - start.y) * dy) / lengthSquared : 0;
	const float clamped = std::clamp(along, 0.0f, 1.0f);
	return std::hypot(point.x - (start.x + clamped * dx), point.y - (start.y + clamped * dy));
}

// How much of a pixel the stroke covers, from the distance of its middle. Taking the nearest segment makes the joins
// and ends round, as SVG's round line joins and caps are.
static float IconStrokeCoverage(const IconStroke& stroke, IconPoint point, float pixelsPerUnit)
{
	float distance = std::numeric_limits<float>::max();
	for (size_t index = 1; index < stroke.points.size(); ++index)
		distance = std::min(distance, DistanceToIconSegment(point, stroke.points[index - 1], stroke.points[index]));
	return std::clamp((stroke.width / 2 - distance) * pixelsPerUnit + 0.5f, 0.0f, 1.0f);
}

static void DrawIconStrokeOver(IconColor& below, uint32_t color, float coverage)
{
	const float alpha = coverage + below.alpha * (1 - coverage);
	if (alpha <= 0)
		return;
	const auto blend = [&](float& part, int shift)
	{
		const float stroke = static_cast<float>((color >> shift) & 0xff) / 255;
		part = (stroke * coverage + part * below.alpha * (1 - coverage)) / alpha;
	};
	blend(below.red, 16);
	blend(below.green, 8);
	blend(below.blue, 0);
	below.alpha = alpha;
}

std::span<const IconStroke> AppIconStrokes() { return kAppIconStrokes; }

std::vector<uint8_t> RenderAppIcon(int size)
{
	const float pixelsPerUnit = static_cast<float>(size) / kAppIconUnits;
	std::vector<uint8_t> pixels;
	pixels.reserve(static_cast<size_t>(size) * static_cast<size_t>(size) * 4);
	for (int row = 0; row < size; ++row)
	{
		for (int column = 0; column < size; ++column)
		{
			const IconPoint middle{
				(static_cast<float>(column) + 0.5f) / pixelsPerUnit, (static_cast<float>(row) + 0.5f) / pixelsPerUnit};
			IconColor color;
			for (const IconStroke& stroke : kAppIconStrokes)
				DrawIconStrokeOver(color, stroke.color, IconStrokeCoverage(stroke, middle, pixelsPerUnit));
			for (const float part : {color.red, color.green, color.blue, color.alpha})
				pixels.push_back(static_cast<uint8_t>(std::lround(part * 255)));
		}
	}
	return pixels;
}

} // namespace platform
