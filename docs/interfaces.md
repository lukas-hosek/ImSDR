# Module interfaces

How sources, demodulators and the baseband recorder connect to the rest of ImSDR. The reasons behind the threads, queues and streams are in [architecture.md](architecture.md).

This file describes the current state, not its history. When an interface changes during implementation, change it here too.

Status: draft. Nothing here is implemented yet.

## Overview

A module has two halves in separate libraries:

| Half | Knows about | Never includes |
|---|---|---|
| **Module**, e.g. `RadioModule` | Samples, settings, files, audio | ImGui, SDL, Vulkan |
| **Panel**, e.g. `RadioPanel` | Its module and ImGui | Anything that processes samples |

The module works without its panel, so tests and the engine need no window.

```
main thread                              module's own thread

RadioPanel --SetSettings()--> RadioModule ==TripleBuffer==> RadioProcessor <-- BlockQueue <-- source
           <---Status()------             <=TripleBuffer===                 --> audio ring, disk thread
```

**The thread rule:** everything in this document is called on the main thread and returns at once, unless a comment says otherwise. Work that takes time is started by the call, and its result shows up in the status.

## Building blocks

### Passing values between threads

```cpp
namespace base
{

// Hands the latest value from one thread to another. Neither side ever waits, and older values are skipped.
// The reader gets a reference, so reading a struct with strings or paths allocates nothing.
template <class T>
class TripleBuffer final
{
public:
	void Write(const T& value); // writing thread only
	bool Fetch();               // reading thread only: true if there is a newer value
	const T& Get() const;       // reading thread only: valid until the next Fetch()
};

}
```

- **Settings** travel from the main thread to the module. The main thread keeps the master copy and is the only writer.
- **Status** travels back. Status structs contain no `std::string`, because the processing thread would have to allocate. Text goes into a `base::FixedString<N>`.
- **One-shot actions**, such as a jump in the player, are a counter plus an argument in the settings message. The module acts when the counter changes.

### Blocks and streams

```cpp
namespace dsp
{

enum class SampleFormat { Ci8, Cu8, Ci16, Cf32 };

struct BlockInfo
{
	uint32_t streamId = 0;      // new after every start and every change of sample rate or decimation
	uint64_t firstSample = 0;   // running count since the stream started
	double sampleRate = 0;      // Hz
	double centerFrequency = 0; // Hz, RF at the antenna
	bool retuned = false;       // the tuning changed somewhere inside this block
	bool samplesLost = false;   // the hardware lost samples around here; how many is unknown
	bool jumped = false;        // the player moved to another position before this block

	// What the recorder needs for its format and metadata
	int decimation = 1;
	bool dcBlocked = false;
	float effectiveBits = 8;
	bool mirrored = false; // raw blocks only: the recorder swaps I and Q as it writes them
	Converter converter;   // already applied to centerFrequency; only for the file's description
};

// Never changes after it is published. Returns to the source's pool with its last reference.
class Block final : public base::RefCounted
{
public:
	const BlockInfo& Info() const;
	SampleFormat Format() const;
	int SampleCount() const;
	std::span<const std::byte> Bytes() const;
	std::span<const std::complex<float>> Samples() const; // Cf32 only
};

using BlockRef = base::Ref<const Block>;

struct QueueHealth
{
	float fill = 0;           // 0 to 1
	uint32_t gaps = 0;        // since the stream started
	uint64_t lostSamples = 0; // in all gaps together
};

// Belongs to one consumer. Its depth is given in time, but it always holds at least four blocks.
class BlockQueue final : public base::RefCounted
{
public:
	explicit BlockQueue(std::chrono::milliseconds depth);

	bool Push(BlockRef block);  // source's thread: false if full
	BlockRef Pop();             // consumer's thread: waits; null after Wake() or at the end of the stream
	bool HasEnded() const;      // consumer's thread: the stream ended and every block was popped
	void Wake();                // any thread
	QueueHealth Health() const; // any thread
};

// One producer, any number of consumers
class BlockStream final
{
public:
	void Add(base::Ref<BlockQueue> queue); // also adds the queue's share of blocks to the pool
	void Remove(const BlockQueue& queue);
	void Publish(BlockRef block);          // source's thread: never waits
	void End();                            // source's thread
};

}
```

- The end of a stream is a flag on the queue, not a block. A full queue can't lose it, so a recording always gets closed.
- The front-end also undoes the mirroring of a converter whose LO is above the RF, by swapping I and Q. Spectrum, demodulators and slices therefore always see upright samples. The recorder does the same to raw blocks, so every file is upright too.

### The processing thread

```cpp
namespace modules
{

// The part of a module that works on samples. Everything here runs on the module's processing thread.
// Tests call it directly, with no thread and no source.
class IBlockProcessor
{
public:
	virtual ~IBlockProcessor() = default;

	virtual void StreamStarted(const dsp::BlockInfo& info) = 0; // the only place that may allocate
	virtual void ApplySettings() = 0;                           // before each block, and after Wake()
	virtual void Process(const dsp::Block& block) = 0;
	virtual void SamplesLost(uint64_t count) = 0;               // the queue was full
	virtual void StreamEnded() = 0;                             // also when the module closes
};

// Owns a queue and a thread, and drives a processor with them
class ProcessingThread final
{
public:
	ProcessingThread(IBlockProcessor& processor, std::string name, std::chrono::milliseconds queueDepth);

	void SetInput(dsp::BlockStream* stream); // null disconnects
	void Wake();                             // settings changed; matters when no blocks arrive
	void Close();                            // finish the queued blocks, then end
	bool IsClosed() const;
	dsp::QueueHealth Health() const;
};

}
```

- `ProcessingThread` compares sample counts and stream ids, so no module has to detect gaps or restarts itself.
- `StreamStarted()` prepares everything any setting could need, such as filters of the greatest length and the chains of all radio modes. Switching the mode later allocates nothing.

## Common to all modules

```cpp
namespace modules
{

// A bookmark changes less than a session: see LoadState()
enum class StateUse { Session, Bookmark };

class IModule
{
public:
	virtual ~IModule() = default;

	virtual std::string_view TypeId() const = 0; // "radio", "hackrf": stored in files, so it never changes

	// Everything the module's UI can set, as JSON. Loading works while the module runs.
	virtual std::string SaveState() const = 0;
	virtual std::expected<void, std::string> LoadState(std::string_view json, StateUse use) = 0;
	virtual std::string ProposeBookmarkName() const = 0;

	// Optional abilities, null when the module doesn't have them at the moment
	virtual ITunable* AsTunable() { return nullptr; }
	virtual IRecordable* AsRecordable() { return nullptr; }

	virtual dsp::QueueHealth Health() const = 0; // for the status bar

	// Disconnects, works off the queued blocks and finishes recordings in the background.
	// The module may be destroyed once IsClosed() is true; that never waits.
	virtual void Close() = 0;
	virtual bool IsClosed() const = 0;
};

}
```

`LoadState()` with `StateUse::Bookmark` leaves alone what belongs to the instance rather than to the signal: label, volume, mute and the recording settings. Otherwise a click on a bookmark could change the volume or the recording folder.

Whether a module is recording isn't part of its state. ImSDR never starts recording by itself after a restart.

### Tuning

Radios, decoders and the recorder's slice look and behave the same in the spectrum and on the second dial.

```cpp
namespace modules
{

// Edges are offsets from the centre. USB has its lower edge at 0, LSB its upper one.
struct Band
{
	double center = 0; // Hz, RF
	double lowEdge = 0;
	double highEdge = 0;
};

enum class BandEdge { Low, High };

class ITunable
{
public:
	virtual ~ITunable() = default;

	virtual Band GetBand() const = 0;
	virtual void SetCenter(double hz) = 0;
	virtual double SnapStep() const = 0;                     // grid for dragging, 0 = none
	virtual bool CanSetEdges() const = 0;                    // false for WFM and the slice
	virtual void SetEdge(BandEdge edge, double offset) = 0;  // limited to what the mode allows
	virtual std::string ShortLabel() const = 0;              // on the spectrum tag
};

}
```

- `AsTunable()` is null for a source and for the recorder in Full mode. The second dial then shows DEMOD and dashes.
- Modules know nothing about the SDR span. The engine keeps every band inside it.
- A block's centre frequency and the module's own give the offset to mix with, so a retune takes effect at exactly the right block. While the band lies outside a block, a radio outputs silence.

### Recording

The REC key in a module's header, the red dot in the collapsed sidebar and the amber warning all use this.

```cpp
namespace modules
{

struct RecordingStatus
{
	enum class State { Off, Recording, Finishing, Failed };

	State state = State::Off;
	double seconds = 0;
	uint64_t bytes = 0;
	uint64_t lostSamples = 0;
	base::FixedString<128> error; // "Disk full, stopped"
};

class IRecordable
{
public:
	virtual ~IRecordable() = default;

	virtual void SetRecording(bool on) = 0;
	virtual RecordingStatus GetRecordingStatus() const = 0;
};

}
```

## Sources

```cpp
namespace modules
{

enum class SourceState { Unavailable, Stopped, Starting, Running, Stopping };

struct SourceStatus
{
	SourceState state = SourceState::Stopped;
	uint32_t hardwareGaps = 0;       // since the stream started
	base::FixedString<96> device;    // "HackRF One · fw 2024.02.1"
	base::FixedString<128> error;    // why it stopped or can't start
};

struct TuningRange
{
	double lowest = 0; // Hz, at the tuner
	double highest = 0;
};

// The transport bar under the waterfall
class ITransport
{
public:
	virtual ~ITransport() = default;

	virtual double Duration() const = 0; // seconds
	virtual double Position() const = 0;
	virtual void Seek(double seconds) = 0;
};

class IIqSource : public IModule
{
public:
	virtual void Start() = 0;
	virtual void Stop() = 0;
	virtual SourceStatus GetStatus() const = 0;

	virtual std::optional<TuningRange> GetTuningRange() const = 0; // empty: can't be tuned, like the player
	virtual void Tune(double tunerHz, const dsp::Converter& converter) = 0;
	virtual double SampleRate() const = 0; // of the DSP stream, as set: the width of the span

	virtual dsp::BlockStream& DspStream() = 0;
	virtual dsp::BlockStream& RecordStream() = 0;

	virtual ITransport* Transport() { return nullptr; }
};

struct SourceDevice
{
	std::string id;    // serial number
	std::string label; // "HackRF One · 2b5a"
};

// One per kind of source. Lists the devices for the source picker and creates the sources.
class ISourceProvider
{
public:
	virtual ~ISourceProvider() = default;

	virtual std::string_view TypeId() const = 0;
	virtual std::string_view Name() const = 0;
	virtual std::vector<SourceDevice> Devices() const = 0; // the last known list, refreshed in the background
	virtual std::unique_ptr<IIqSource> Create(ModuleContext& context, std::string_view deviceId) = 0;
};

}
```

- `Tune()` takes the tuner's frequency and the converter together, so that a block is never marked with a mix of old and new values. The source only uses the converter to mark its blocks with the RF and to undo mirroring.
- The player can't be tuned. It marks its blocks with the RF centre frequency stored in the file, and ignores the converter.
- The centre frequency and the converter belong to the engine, so a source's saved state contains neither.
- All libhackrf calls run on one device control thread, owned by the HackRF's provider. It opens and sets up the device, looks for devices once a second, and polls the loss counter.
- All live sources share `SourcePipeline`: block pool, front-end thread and both streams. A new SDR only has to deliver raw buffers and control its hardware.

## Demodulators

```cpp
namespace modules
{

class IDemodulator : public IModule
{
public:
	virtual void SetInput(dsp::BlockStream* dspStream) = 0; // null: no source
};

// What a module gets from the app when it is created
struct ModuleContext
{
	audio::Mixer& mixer;
	std::filesystem::path recordingFolder; // the default, before the user picks another one
};

struct DemodulatorType
{
	std::string_view typeId; // "radio"
	std::string_view name;   // "Radio"
	std::string_view hint;   // "FM AM SSB CW", in the add menu
	std::unique_ptr<IDemodulator> (*create)(ModuleContext& context);
};

// Filled once at startup, see "Registration"
class ModuleRegistry final
{
public:
	void Add(std::unique_ptr<ISourceProvider> provider);
	void Add(const DemodulatorType& type);

	std::span<const std::unique_ptr<ISourceProvider>> Sources() const;
	std::span<const DemodulatorType> Demodulators() const;
};

}
```

## Baseband recorder

There is exactly one, so `BasebandRecorder` is a plain class that implements `IModule`, `IRecordable` and, in Slice mode, `ITunable`. Its `SetInput(IIqSource*)` gets the whole source: Full mode takes the Record stream, Slice mode the DSP stream.

## Panels

```cpp
namespace modules
{

class IModulePanel
{
public:
	virtual ~IModulePanel() = default;

	virtual std::string Title() const = 0;   // "RADIO 1"
	virtual std::string Summary() const = 0; // shown while collapsed
	virtual void DrawBody() = 0;
	virtual bool HasSettings() const { return false; } // whether the header has a cog
	virtual void DrawSettings() {}                     // the content of the cog's popover
};

using PanelFactory = std::unique_ptr<IModulePanel> (*)(IModule& module);

class PanelRegistry final
{
public:
	void Add(std::string_view typeId, PanelFactory factory);
	std::unique_ptr<IModulePanel> Create(IModule& module) const;
};

}
```

The sidebar draws what all modules share: header, REC key, cog, close key, popover frame and the icon in the collapsed sidebar. A panel only draws its own controls. The spectrum draws the bands from `ITunable`, so no module draws on it.

## Registration

A module never knows about its panel; otherwise it would have to link ImGui. Each module has one function that registers both halves. It lives in the panel's library, which already knows the module:

```cpp
namespace modules
{

void RegisterHackRf(ModuleRegistry& modules, PanelRegistry& panels);
void RegisterPlayer(ModuleRegistry& modules, PanelRegistry& panels);
void RegisterRadio(ModuleRegistry& modules, PanelRegistry& panels);
void RegisterBasebandRecorder(PanelRegistry& panels); // always exists, so only its panel is registered

}
```

`app/` calls them once at startup, one line per module. A test or a tool without a window fills only the `ModuleRegistry`, by adding the module's type or provider directly.

The UI creates the panels, not the engine:

1. The user adds a demodulator or picks a source, and the engine creates the module from the `ModuleRegistry`.
2. The sidebar sees a module without a panel, and creates one from the `PanelRegistry` by the module's `TypeId()`. The panel keeps a reference to its module.
3. The sidebar destroys the panel before the engine closes the module.

## Example: Radio

Shortened, to show the pattern every module follows.

```cpp
namespace modules
{

enum class RadioMode { Wfm, Nfm, Am, Usb, Lsb, Cw };
enum class Agc { Off, Slow, Fast };

// Kept per mode, so that switching modes brings back the settings used there last
struct RadioModeSettings
{
	double lowEdge = -100'000;
	double highEdge = 100'000;
	double snapHz = 100'000;
	std::optional<float> squelchDb; // empty = off
	Agc agc = Agc::Slow;
};

struct RadioSettings
{
	int version = 1;
	double frequency = 100'000'000;
	RadioMode mode = RadioMode::Wfm;
	RadioModeSettings wfm;
	RadioModeSettings nfm{.lowEdge = -6'250, .highEdge = 6'250, .snapHz = 12'500};
	// ... am, ssb, cw, and what only one mode has, such as stereo and de-emphasis

	// Left alone by bookmarks
	std::string label = "Radio 1";
	float volume = 0.7f;
	bool muted = false;
	std::filesystem::path recordingFolder;
	std::string recordingName = "{date}_{label}_{freq}";
};

struct RadioStatus
{
	float signalDb = -120;
	float audioLevel = 0;
	bool squelchOpen = false;
	base::FixedString<8> stationName;
	base::FixedString<64> radioText;
};

// What the main thread sends to the processor. Recording isn't a setting, so it isn't saved.
struct RadioControl
{
	RadioSettings settings;
	bool recording = false;
};

class RadioModule final : public IDemodulator, public ITunable, public IRecordable
{
public:
	explicit RadioModule(ModuleContext& context);

	const RadioSettings& Settings() const;
	void SetSettings(const RadioSettings& settings); // keeps the copy, writes _control, wakes the thread
	const RadioStatus& Status();

	// ... IDemodulator, ITunable and IRecordable

private:
	RadioControl _current; // the main thread's master copy
	base::TripleBuffer<RadioControl> _control;
	base::TripleBuffer<RadioStatus> _status;
	std::unique_ptr<IBlockProcessor> _processor;
	std::unique_ptr<ProcessingThread> _thread; // last, so that it ends before anything it uses
};

}
```

The panel edits a copy and hands it back:

```cpp
void RadioPanel::DrawBody()
{
	RadioSettings settings = _radio.Settings();
	bool changed = ModeKeys(settings.mode);
	changed |= VolumeSlider(settings.volume);
	// ...
	if (changed)
		_radio.SetSettings(settings);
}
```

## What the engine does

`engine::Receiver` lives on the main thread and is the only owner of modules. It does everything that involves more than one of them:

- **Active source:** creates it, starts and stops it, and connects the demodulators and the recorder to its streams.
- **Frequencies:** owns the SDR's centre frequency and the converter, and calls `Tune()`.
- **Span rules:** keeps every band inside the span, through `ITunable`.
- **Session and bookmarks:** stores each module as its `TypeId()`, its frequency and the JSON from `SaveState()`.
- **Closing modules:** see below.

### Removing a module

1. The user presses ×. The sidebar destroys the panel and the engine calls `Close()`.
2. The engine moves the module to a list of closing modules.
3. The module works off its queue, writes the file's metadata and closes the file.
4. The engine looks at the list once per frame and destroys the modules that are closed.

### Quitting

1. The source stops and the engine closes all modules, as above.
2. The window stays open until the last one is closed. If that takes noticeable time, it shows which recordings are being finished (plate Q on the canvas).
3. "Quit now", or closing the window a second time, ends the app at once. The recordings stay usable, because their metadata is written when they start, but the last seconds may be missing.

### Stopping

When the source stops or is unplugged, the streams end. Open recordings are finished, and the modules stay ready for the next start.

## Files

| Where | What |
|---|---|
| `base/` | `TripleBuffer`, `FixedString`, `Ref`, `RefCounted` |
| `dsp/` | `Block`, `BlockQueue`, `BlockStream`, `Converter`, front-end |
| `modules/` | The interfaces, `ModuleRegistry`, `ProcessingThread`, `SourcePipeline` |
| `modules/panels/` | `IModulePanel`, `PanelRegistry` |
| `modules/demods/radio/` | Two libraries: `radio` without ImGui, `radio-panel` with it |
| `engine/` | `Receiver`. Uses the modules, never the panels |
