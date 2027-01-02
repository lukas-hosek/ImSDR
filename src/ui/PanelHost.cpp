// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#include "ui/PanelHost.hpp"

#include "io/DiskSpace.hpp"
#include "modules/IRecordable.hpp"
#include "platform/Folders.hpp"
#include "ui/ConstellationView.hpp"

#include <algorithm>
#include <utility>

namespace ui
{

PanelHost::PanelHost(const platform::Window& window, const gpu::Device& device, SourcePicker& sourcePicker,
	engine::Receiver& receiver)
	: _device(device), _sourcePicker(sourcePicker), _receiver(receiver), _folderDialog(window)
{
}

void PanelHost::AskForRecordingFolder(modules::IModule& module)
{
	const modules::IRecordable* const recordable = module.AsRecordable();
	if (recordable == nullptr)
		return;
	_folderModule = &module;
	_error.clear();
	// The default folder is only made by the first recording, so the dialog may have to start above it
	_folderDialog.Show(io::ExistingFolderAbove(recordable->RecordingFolder()));
}

std::string PanelHost::DescribeFolder(const std::filesystem::path& folder) const
{
	return platform::DescribeFolder(folder);
}

std::filesystem::path PanelHost::ParseFolder(std::string_view text) const { return platform::ParseFolder(text); }

std::unique_ptr<modules::IConstellationView> PanelHost::CreateConstellationView() const
{
	return std::make_unique<ConstellationView>(_device);
}

bool PanelHost::Exists(const modules::IModule& module) const
{
	if (&module == &_receiver.Source() || &module == &_receiver.Recorder())
		return true;
	return std::ranges::any_of(_receiver.Demodulators(),
		[&module](const std::unique_ptr<modules::IDemodulator>& demodulator) { return demodulator.get() == &module; });
}

void PanelHost::Update()
{
	std::optional<std::expected<std::filesystem::path, std::string>> result = _folderDialog.TakeResult();
	if (!result)
		return;
	modules::IModule* const module = std::exchange(_folderModule, nullptr);
	if (!*result)
	{
		_error = result->error();
		return;
	}
	// The module may have been removed while the dialog was open
	if (module == nullptr || !Exists(*module))
		return;
	if (modules::IRecordable* const recordable = module->AsRecordable())
		recordable->SetRecordingFolder(**result);
}

} // namespace ui
