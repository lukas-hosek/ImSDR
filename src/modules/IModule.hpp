// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
#pragma once

#include "audio/Mixer.hpp"
#include "dsp/StreamReader.hpp"
#include "io/RecordingFile.hpp"

#include <expected>
#include <filesystem>
#include <string>
#include <string_view>

namespace modules
{

class ITunable;
class IRecordable;

// How much of a state is loaded: see LoadState()
enum class StateUse
{
	Session,
	Bookmark,
	NewModule // what another module of its kind hands on to one that the user adds
};

// A source, a demodulator or the baseband recorder. All methods are for the main thread and return at once.
class IModule
{
public:
	virtual ~IModule() = default;

	virtual std::string_view TypeId() const = 0; // "radio", "hackrf": stored in files, so it never changes
	virtual std::string Label() const = 0; // "Radio 2", "HackRF One"

	virtual void Update() = 0; // once per frame, also while closing: fetches the latest status

	// Everything the module's UI can set except frequencies, as JSON. Loading works while the module runs.
	// With StateUse::Bookmark, only what SaveBookmarkState() holds changes. With StateUse::NewModule, what belongs to
	// one instance or one signal stays as it is: label, volume, mode and squelch.
	virtual std::string SaveState() const = 0;
	virtual std::expected<void, std::string> LoadState(std::string_view json, StateUse use) = 0;
	// The part of the state that it takes to receive the signal again
	virtual std::string SaveBookmarkState() const { return SaveState(); }
	virtual std::string ProposeBookmarkName() const = 0;

	// Optional abilities, null when the module doesn't have them at the moment
	virtual ITunable* AsTunable() { return nullptr; }
	virtual IRecordable* AsRecordable() { return nullptr; }

	virtual dsp::QueueHealth Health() const = 0; // for the status bar and its tooltip

	// Disconnects, works off the queued blocks and finishes recordings in the background.
	// The module may be destroyed once IsClosed() is true; that never waits.
	virtual void Close() = 0;
	virtual bool IsClosed() const = 0;
};

// What a module gets from the app when it is created
struct ModuleContext
{
	audio::Mixer& mixer;
	std::filesystem::path recordingFolder = {}; // the default, before the user picks another one
	std::filesystem::path basebandFolder = {}; // the same for the baseband recorder
	io::RecordingFileOpener openRecordingFile = io::CreateRecordingFile; // tests give a fake disk
};

} // namespace modules
