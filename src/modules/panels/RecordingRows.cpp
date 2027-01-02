// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/panels/RecordingRows.hpp"

#include "modules/IRecordable.hpp"

#include <cmath>
#include <imgui.h>
#include <imgui_bevel/Bevel.hpp>
#include <imgui_bevel/Form.hpp>
#include <imgui_bevel/Paragraph.hpp>
#include <imgui_bevel/Style.hpp>

namespace modules
{

// At 1x scale, from the plate FolderPattern
constexpr float kDialogKeyGap = 2;
constexpr float kMacroTooltipWidth = 300;
constexpr float kMacroHelpColumn = 72;
constexpr float kMacroTooltipGap = 8;

constexpr const char* kFolderHelp = "Filled in when a recording begins. The folder is made if it does not exist. "
	"Empty: ";
constexpr const char* kNameHelp = "Filled in when a recording begins. A file never replaces another one: the new one "
	"gets a number at the end.";

// For the field that was drawn last: all of its text, which may be too long for it, the macros, and the help
static void DrawMacroTooltip(IModule& module, const std::string& pattern, const std::string& help)
{
	if (!ImGui::IsItemHovered() || !ImGui::BeginTooltip())
		return;
	const bevel::Style& style = bevel::GetStyle();
	const float scale = bevel::DpiScale();
	const float width = std::round(kMacroTooltipWidth * scale);
	const float helpColumn = std::round(kMacroHelpColumn * scale);
	const ImVec2 gap(0, std::round(kMacroTooltipGap * scale));
	ImGui::PushFont(style.fonts.regular, style.fonts.captionSize);
	ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 0));

	ImGui::PushStyleColor(ImGuiCol_Text, style.colors.accentText);
	bevel::Paragraph(pattern.c_str(), width);
	ImGui::PopStyleColor();
	ImGui::Dummy(gap);
	const float left = ImGui::GetCursorPosX();
	for (const RecordingMacro& macro : module.AsRecordable()->RecordingMacros())
	{
		bevel::Paragraph(("{" + macro.name + "}").c_str());
		ImGui::SameLine(left + helpColumn);
		ImGui::PushStyleColor(ImGuiCol_Text, style.colors.mutedText);
		bevel::Paragraph(macro.help.c_str(), width - helpColumn);
		ImGui::PopStyleColor();
	}
	ImGui::Dummy(gap);
	bevel::Paragraph(help.c_str(), width);

	ImGui::PopStyleVar();
	ImGui::PopFont();
	ImGui::EndTooltip();
}

void RecordingRows::Render(IModule& module, std::filesystem::path& folder, const std::filesystem::path& defaultFolder,
	std::string& namePattern, const char* defaultName, IPanelHost& host, float controlColumn)
{
	_dialogKey.SetHeight(bevel::Bevel::FieldHeight());
	bevel::Form::Row("Folder", controlColumn, _dialogKey, kDialogKeyGap);
	const std::string defaultText = host.DescribeFolder(defaultFolder);
	std::string text = folder.empty() ? defaultText : host.DescribeFolder(folder);
	if (_folderField.Render(text, defaultText.c_str()))
	{
		folder = host.ParseFolder(text);
		if (folder == defaultFolder)
			folder.clear();
	}
	DrawMacroTooltip(module, text.empty() ? defaultText : text, kFolderHelp + defaultText);
	if (bevel::Form::KeysAtEnd(_dialogKey, 0, 0, kDialogKeyGap) == 0)
		host.AskForRecordingFolder(module);

	bevel::Form::Row("Name", controlColumn);
	_nameField.Render(namePattern, defaultName);
	DrawMacroTooltip(module, namePattern.empty() ? defaultName : namePattern, kNameHelp);
}

} // namespace modules
