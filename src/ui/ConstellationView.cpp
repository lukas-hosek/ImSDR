// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "ui/ConstellationView.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <imgui_bevel/Bevel.hpp>
#include <imgui_bevel/Style.hpp>

namespace ui
{

constexpr float kDotSize = 1.6f; // px at 1x scale
constexpr std::array<float, gpu::Constellation::kBatches> kOpacities = {0.95f, 0.6f, 0.35f, 0.2f};

void ConstellationView::Draw(ImVec2 min, float size, float reach, ImU32 color)
{
	// The screen has more pixels than ImGui has units on some desktops
	const float pixelsPerUnit = ImGui::GetIO().DisplayFramebufferScale.x;
	const gpu::ConstellationView view{
		.size = static_cast<uint32_t>(std::max(std::lround(size * pixelsPerUnit), 1l)),
		.reach = reach,
		.dotSize = kDotSize * bevel::DpiScale() * pixelsPerUnit,
		.opacities = kOpacities,
		.color = color,
	};
	const VkExtent2D extent{view.size, view.size};
	const bool isNew = _image.Reserve(extent);
	if (isNew || view != _drawnView || _constellation.Version() != _drawnVersion)
	{
		_constellation.Draw(view, _image.Image());
		_drawnView = view;
		_drawnVersion = _constellation.Version();
		++_drawnPictures;
	}
	_image.Draw(ImGui::GetWindowDrawList(), min, ImVec2(min.x + size, min.y + size), extent,
		bevel::Bevel::FrameRadius() - bevel::Bevel::EdgeWidth(), ImDrawFlags_RoundCornersAll);
}

} // namespace ui
