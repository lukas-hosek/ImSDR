// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "ui/SourcePicker.hpp"

#include "base/Paths.hpp"
#include "io/BasebandReader.hpp"

#include <algorithm>
#include <format>
#include <ranges>
#include <imgui_bevel/Style.hpp>

namespace ui
{

// At 1x scale
constexpr float kPickerWidth = 230.0f;

SourcePicker::SourcePicker(const platform::Window& window, const modules::ModuleRegistry& registry,
	engine::Receiver& receiver, OpenRefusedDialog& refusedDialog)
	: _registry(registry), _receiver(receiver), _refusedDialog(refusedDialog),
	  _fileDialog(window, "Baseband recordings", io::BasebandReader::Extensions())
{
}

void SourcePicker::Render()
{
	TakePickedFile();
	ListSources();
	const auto active = std::ranges::find(_entries, _receiver.ActiveSource(), &Entry::id);
	const int activeIndex = active != _entries.end() ? static_cast<int>(active - _entries.begin()) : -1;

	ImGui::SetNextItemWidth(kPickerWidth * bevel::DpiScale());
	const int picked = _list.Render(ActiveName(activeIndex), activeIndex, _options);
	if (picked >= 0)
		Pick(_entries[static_cast<size_t>(picked)]);
}

void SourcePicker::AskForFile(const modules::IModule& source)
{
	if (&source == &_receiver.Source() && _receiver.Source().AsFileSource() != nullptr)
		Pick({_receiver.ActiveSource(), true});
}

std::optional<engine::SourceId> SourcePicker::FirstSdr() const
{
	for (const auto& [entry, option] : std::views::zip(_entries, _options))
	{
		if (!entry.playsFiles && option.enabled)
			return entry.id;
	}
	return std::nullopt;
}

void SourcePicker::ListSources()
{
	_entries.clear();
	_options.clear();
	for (const std::unique_ptr<modules::ISourceProvider>& provider : _registry.Sources())
	{
		const std::string typeId(provider->TypeId());
		const bool playsFiles = provider->PlaysFiles();
		const std::vector<modules::SourceDevice> devices = provider->Devices();
		if (devices.empty())
		{
			_entries.push_back({{typeId, ""}, playsFiles});
			_options.push_back({.label = std::string(provider->Name()), .note = "not found", .enabled = false});
		}
		for (const modules::SourceDevice& device : devices)
		{
			_entries.push_back({{typeId, device.id}, playsFiles});
			if (playsFiles)
				_options.push_back({.label = device.label + "…", .note = "opens a file"});
			else
				_options.push_back({.label = device.label, .note = ""});
		}
	}
}

std::string SourcePicker::ActiveName(int activeIndex) const
{
	modules::IIqSource& source = _receiver.Source();
	const modules::IFileSource* const player = source.AsFileSource();
	if (player != nullptr && !player->File().empty())
		return std::format("{} · {}", source.Label(), base::ToUtf8(player->File().stem()));
	// The label in the list says which one it is, but it may be unplugged
	if (player == nullptr && activeIndex >= 0)
		return _options[static_cast<size_t>(activeIndex)].label;
	return source.Label();
}

void SourcePicker::Pick(const Entry& entry)
{
	if (!entry.playsFiles)
	{
		_receiver.SelectSource(entry.id);
		return;
	}
	// The source changes only if the user really picks a file
	_error.clear();
	_dialogSource = entry.id;
	const modules::IFileSource* const player = _receiver.Source().AsFileSource();
	_fileDialog.Show(player != nullptr ? player->File().parent_path() : std::filesystem::path());
}

void SourcePicker::TakePickedFile()
{
	const std::optional<std::expected<std::filesystem::path, std::string>> file = _fileDialog.TakeResult();
	if (!file)
		return;
	if (!*file)
	{
		_error = file->error();
		return;
	}
	if (std::expected<void, std::string> opened = _receiver.OpenFile(_dialogSource, **file); !opened)
		_refusedDialog.Show(**file, std::move(opened.error()));
}

} // namespace ui
