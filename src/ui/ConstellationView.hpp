// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "gpu/Constellation.hpp"
#include "modules/panels/IConstellationView.hpp"
#include "ui/ImGuiImage.hpp"

#include <cstdint>

namespace ui
{

// Has the GPU draw the dots, and only when they look different from the last time. Then it's one image for ImGui.
class ConstellationView final : public modules::IConstellationView
{
public:
	explicit ConstellationView(const gpu::Device& device) : _image(device), _constellation(device) {}

	void AddBatch(std::span<const std::complex<int16_t>> symbols) override { _constellation.AddBatch(symbols); }
	void Clear() override { _constellation.Clear(); }
	void Draw(ImVec2 min, float size, float reach, ImU32 color) override;

	[[nodiscard]] int DrawnPictures() const { return _drawnPictures; } // by the GPU

private:
	ImGuiImage _image; // before the constellation, which finishes drawing before it goes
	gpu::Constellation _constellation;
	gpu::ConstellationView _drawnView;
	uint64_t _drawnVersion = 0;
	int _drawnPictures = 0;
};

} // namespace ui
