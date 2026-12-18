// SPDX-License-Identifier: MIT
// imgui-bevel - copyright (c) 2026 Lukas Hosek
#pragma once
#include <imgui.h>

namespace bevel
{

// Greys out the controls that are drawn into the current window during the lifetime of the object, and keeps the mouse
// from them. For a slider, a list, a field or rows of a list that can't be used at the moment:
//
//     Form::Row("Rate", column);
//     GreyedOut greyedOut(isLocked);
//     slider.Render(stop, stopCount, text);
//
// A KeyGroup, a PushButton and a FrequencyDial have a greyed-out look of their own.
class GreyedOut
{
public:
	explicit GreyedOut(bool isGreyedOut = true);
	~GreyedOut();
	GreyedOut(const GreyedOut&) = delete;
	GreyedOut& operator=(const GreyedOut&) = delete;

private:
	ImDrawList* _drawList{nullptr}; // null if nothing is greyed out
	int _firstVertex{0};
};

} // namespace bevel
