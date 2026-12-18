// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "engine/Receiver.hpp"
#include "modules/panels/IPanelHost.hpp"
#include "platform/OpenFileDialog.hpp"
#include "ui/SourcePicker.hpp"

#include <string>

namespace ui
{

// What the modules' panels ask of the app's window: the system's dialogs, how a folder reads, and tuning
class PanelHost final : public modules::IPanelHost
{
public:
	PanelHost(const platform::Window& window, SourcePicker& sourcePicker, engine::Receiver& receiver);

	// Once per frame: gives the folder that the user picked to its module, if that is still there
	void Update();
	// Why a dialog couldn't be shown, until the next try
	const std::string& Error() const { return _error.empty() ? _sourcePicker.Error() : _error; }

	void AskForFile(const modules::IModule& source) override { _sourcePicker.AskForFile(source); }
	void AskForRecordingFolder(modules::IModule& module) override;
	void MoveBand(modules::IModule& module, double centerHz) override;
	std::string DescribeFolder(const std::filesystem::path& folder) const override;

private:
	bool Exists(const modules::IModule& module) const;

	SourcePicker& _sourcePicker;
	engine::Receiver& _receiver;
	platform::OpenFileDialog _folderDialog;
	modules::IModule* _folderModule = nullptr; // that the folder is for
	std::string _error;
};

} // namespace ui
