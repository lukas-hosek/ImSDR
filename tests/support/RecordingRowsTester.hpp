// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/IModule.hpp"
#include "modules/IRecordable.hpp"
#include "support/ImGuiTester.hpp"
#include "support/Test.hpp"

#include <string>
#include <string_view>

namespace test
{

// Of the text field that is being edited
inline void EmptyTextField(ImGuiTester& gui)
{
	gui.Key(ImGuiKey_End);
	ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, true);
	gui.Key(ImGuiKey_Home);
	ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, false);
	gui.Key(ImGuiKey_Delete);
}

struct RecordingField
{
	ImVec2 position;
	std::string text;
	std::string help; // what only its own tooltip says
};

inline size_t CountText(std::string_view text, std::string_view part)
{
	size_t count = 0;
	for (size_t at = text.find(part); at != std::string_view::npos; at = text.find(part, at + part.size()))
		++count;
	return count;
}

// The fields for the folder and the name of a module's recordings show all of their text and explain all macros
inline void CheckMacroTooltips(ImGuiTester& gui, modules::IModule& module, ImVec2 folder, ImVec2 name,
	const std::string& namePattern)
{
	const std::string folderText = "at " + module.AsRecordable()->RecordingFolder().string();
	for (const RecordingField& field : {RecordingField{folder, folderText, "Empty: "},
		RecordingField{name, namePattern, "never replaces another"}})
	{
		gui.MoveTo({1, 1});
		const std::string before = gui.ReadText();
		CHECK(!before.contains(field.help));
		gui.MoveTo(field.position);
		const std::string text = gui.ReadText();
		CHECK_EQUAL(CountText(text, field.text), CountText(before, field.text) + 1);
		CHECK(text.contains("Filled in when a recording begins"));
		CHECK(text.contains(field.help));
		for (const modules::RecordingMacro& macro : module.AsRecordable()->RecordingMacros())
		{
			CHECK(text.contains("{" + macro.name + "}"));
			CHECK(text.contains(macro.help));
		}
	}
}

} // namespace test
