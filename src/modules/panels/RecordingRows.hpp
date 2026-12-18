// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/panels/IPanelHost.hpp"

#include <filesystem>
#include <imgui_bevel/ComboBox.hpp>
#include <imgui_bevel/TextField.hpp>
#include <string>

namespace modules
{

// The rows of a form that say where a module's next recordings go, and what they are called
class RecordingRows final
{
public:
	// module is recordable. An empty folder stands for the default one.
	void Render(IModule& module, std::filesystem::path& folder, const std::filesystem::path& defaultFolder,
		std::string& namePattern, const char* defaultName, IPanelHost& host, float controlColumn);

private:
	bevel::ComboBox _folderList{"folder"};
	bevel::TextField _nameField{"name"};
};

} // namespace modules
