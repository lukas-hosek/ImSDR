// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "modules/panels/IPanelHost.hpp"

#include <filesystem>
#include <imgui_bevel/Icons.hpp>
#include <imgui_bevel/KeyGroup.hpp>
#include <imgui_bevel/TextField.hpp>
#include <string>

namespace modules
{

// The rows of a form that say where a module's next recordings go, and what they are called
class RecordingRows final
{
public:
	// module is recordable. An empty folder or pattern stands for the default one.
	void Render(IModule& module, std::filesystem::path& folder, const std::filesystem::path& defaultFolder,
		std::string& namePattern, const char* defaultName, IPanelHost& host, float controlColumn);

private:
	static constexpr size_t kMaxFolderLength = 4095; // the longest path that Linux has

	bevel::TextField _folderField{"folder", kMaxFolderLength};
	bevel::KeyGroup _dialogKey{"folder dialog", {{.label = "Pick a folder", .icon = bevel::icons::DrawEllipsis}}};
	bevel::TextField _nameField{"name"};
};

} // namespace modules
