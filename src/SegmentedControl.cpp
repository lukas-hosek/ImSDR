// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#include "imgui_bevel/SegmentedControl.hpp"
#include <vector>

namespace bevel
{

namespace
{

std::vector<KeySpec> TextKeys(std::span<const char* const> labels)
{
	std::vector<KeySpec> keys;
	keys.reserve(labels.size());
	for (const char* label : labels)
		keys.push_back(KeySpec{label});
	return keys;
}

} // namespace

SegmentedControl::SegmentedControl(std::string id, std::span<const char* const> labels)
	: _keys(std::move(id), TextKeys(labels))
{
}

bool SegmentedControl::Render(int& selectedIndex, uint32_t disabledMask)
{
	uint32_t onMask = selectedIndex >= 0 && selectedIndex < 32 ? 1u << selectedIndex : 0u;
	int clicked = _keys.Render(onMask, disabledMask);
	if (clicked < 0 || clicked == selectedIndex)
		return false;
	selectedIndex = clicked;
	return true;
}

} // namespace bevel
