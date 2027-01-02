// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/IModule.hpp"
#include "modules/IRecordable.hpp"
#include "support/ImGuiTester.hpp"
#include "support/Test.hpp"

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

// The fields for the folder and the name of a module's recordings explain all of its macros
inline void CheckMacroTooltips(ImGuiTester& gui, modules::IModule& module, ImVec2 folder, ImVec2 name)
{
	for (const ImVec2 field : {folder, name})
	{
		gui.MoveTo(field);
		const std::string text = gui.ReadText();
		CHECK(text.contains("Filled in when a recording begins"));
		for (const modules::RecordingMacro& macro : module.AsRecordable()->RecordingMacros())
		{
			CHECK(text.contains("{" + macro.name + "}"));
			CHECK(text.contains(macro.help));
		}
	}
}

} // namespace test
