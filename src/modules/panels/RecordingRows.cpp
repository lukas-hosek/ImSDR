// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "modules/panels/RecordingRows.hpp"

#include <format>
#include <imgui.h>
#include <imgui_bevel/Form.hpp>
#include <imgui_bevel/Paragraph.hpp>
#include <imgui_bevel/Style.hpp>
#include <vector>

namespace modules
{

constexpr float kRecordingNameHelpWidth = 300; // at 1x scale
constexpr const char* kRecordingNameHelp = "are filled in when a recording begins. A file never replaces another one: "
	"the new one gets a number at the end.";

void RecordingRows::Render(IModule& module, std::filesystem::path& folder, const std::filesystem::path& defaultFolder,
	std::string& namePattern, const char* defaultName, const char* nameFields, IPanelHost& host, float controlColumn)
{
	// The folder in use, the default one if another is in use, and the system's dialog for any other
	bevel::Form::Row("Folder", controlColumn);
	const bool isDefault = folder.empty();
	const std::string shown = host.DescribeFolder(isDefault ? defaultFolder : folder);
	std::vector<bevel::ComboOption> options = {{.label = shown}};
	if (!isDefault)
		options.push_back({.label = host.DescribeFolder(defaultFolder), .note = "default"});
	options.push_back({.label = "Other folder…", .note = "opens a dialog"});
	const int picked = _folderList.Render(shown, 0, options);
	if (picked == static_cast<int>(options.size()) - 1)
		host.AskForRecordingFolder(module);
	else if (picked == 1)
		folder.clear();

	bevel::Form::Row("Name", controlColumn);
	_nameField.Render(namePattern, defaultName);
	if (ImGui::IsItemHovered())
		bevel::Tooltip(std::format("{} {}", nameFields, kRecordingNameHelp).c_str(),
			kRecordingNameHelpWidth * bevel::DpiScale());
}

} // namespace modules
