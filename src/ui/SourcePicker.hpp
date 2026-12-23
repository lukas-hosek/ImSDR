// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "engine/Receiver.hpp"
#include "platform/OpenFileDialog.hpp"
#include "ui/OpenRefusedDialog.hpp"

#include <imgui_bevel/ComboBox.hpp>
#include <optional>
#include <string>
#include <vector>

namespace ui
{

// The list of all sources in the top bar. Choosing one that plays files asks for the file first. It also asks for one
// for the panel of such a source.
class SourcePicker final
{
public:
	// The dialog shows why a file that the user picked can't be played
	SourcePicker(const platform::Window& window, const modules::ModuleRegistry& registry, engine::Receiver& receiver,
		OpenRefusedDialog& refusedDialog);

	// At the cursor
	void Render();
	// For this source, if it plays files and is the active one
	void AskForFile(const modules::IModule& source);
	// The first device in the list that doesn't play files, as of the last Render. None while none is plugged in.
	std::optional<engine::SourceId> FirstSdr() const;

	// Why the file dialog couldn't be shown, until the next try
	const std::string& Error() const { return _error; }

private:
	struct Entry
	{
		engine::SourceId id;
		bool playsFiles = false;
	};

	void ListSources();
	void Pick(const Entry& entry);
	void TakePickedFile();
	std::string ActiveName(int activeIndex) const;

	const modules::ModuleRegistry& _registry;
	engine::Receiver& _receiver;
	OpenRefusedDialog& _refusedDialog;

	bevel::ComboBox _list{"source"};
	// The rows of the list
	std::vector<Entry> _entries;
	std::vector<bevel::ComboOption> _options;

	platform::OpenFileDialog _fileDialog;
	engine::SourceId _dialogSource; // that the file is for
	std::string _error;
};

} // namespace ui
