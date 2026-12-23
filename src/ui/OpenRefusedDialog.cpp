// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "ui/OpenRefusedDialog.hpp"

#include "base/Paths.hpp"
#include "ui/Drawing.hpp"

#include <imgui_bevel/Form.hpp>
#include <imgui_bevel/Paragraph.hpp>
#include <imgui_bevel/Style.hpp>
#include <utility>

namespace ui
{

// Between the name of the file and the reason, at 1x scale, from the plate OpenRefused
constexpr float kRefusedReasonGap = 6.0f;

OpenRefusedDialog::OpenRefusedDialog() : _dialog("open refused", kDialogWidth) {}

void OpenRefusedDialog::Show(const std::filesystem::path& file, std::string reason)
{
	_isToOpen = true;
	_fileName = base::ToUtf8(file.filename());
	_reason = std::move(reason);
}

void OpenRefusedDialog::Render(const ImRect& area)
{
	if (std::exchange(_isToOpen, false))
		_dialog.Open();
	if (!_dialog.BeginDialog(area))
		return;
	const bevel::Style& style = bevel::GetStyle();
	ImGui::PushStyleVarY(ImGuiStyleVar_ItemSpacing, Scaled(kDialogPartGap));
	bevel::Form::Section("CAN'T OPEN THE RECORDING");

	const float width = ImGui::GetContentRegionAvail().x;
	ImGui::PushFont(nullptr, style.fonts.smallSize);
	ImGui::PushStyleVarY(ImGuiStyleVar_ItemSpacing, Scaled(kRefusedReasonGap));
	bevel::Paragraph(_fileName.c_str(), width);
	ImGui::PopStyleVar();
	ImGui::PushStyleColor(ImGuiCol_Text, style.colors.valueText);
	bevel::Paragraph(_reason.c_str(), width);
	ImGui::PopStyleColor();
	ImGui::PopFont();

	bevel::Form::Rule();
	if (bevel::Form::CaptionRow("The source from before stays as it was.", _okKey))
		ImGui::CloseCurrentPopup();
	ImGui::PopStyleVar();
	_dialog.End();
}

} // namespace ui
