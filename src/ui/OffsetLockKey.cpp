// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "ui/OffsetLockKey.hpp"

#include <imgui_bevel/Icons.hpp>
#include <imgui_bevel/Paragraph.hpp>

namespace ui
{

OffsetLockKey::OffsetLockKey(engine::Receiver& receiver)
	: _receiver(receiver),
	  _key("offset lock", {{
		.label = "offset lock",
		.icon = bevel::icons::DrawPadlockOpen,
		.iconOn = bevel::icons::DrawPadlock,
	  }})
{
}

void OffsetLockKey::Render()
{
	const bool isFile = _receiver.Source().AsFileSource() != nullptr;
	const bool isOn = _receiver.HasOffsetLock();
	if (_key.Render(isOn ? 1u : 0u, isFile ? 1u : 0u) == 0)
		_receiver.SetOffsetLock(!isOn);
	// The key is the last item, and greyed out it can still explain itself
	if (ImGui::IsItemHovered())
		bevel::Tooltip(isFile ? "Not used with a file: its centre can't move"
			: "Lock radios and the slice to the SDR's centre");
}

std::optional<SpanGrid> OffsetLockKey::DragGrid() const
{
	const modules::ITunable* const tunable = _receiver.Selected().AsTunable();
	if (!_receiver.HasOffsetLock() || tunable == nullptr)
		return std::nullopt;
	return SpanGrid{
		.offset = tunable->GetBand().center - _receiver.CenterFrequency(),
		.step = tunable->SnapStep(),
		.centers = _receiver.CenterRange(),
	};
}

} // namespace ui
