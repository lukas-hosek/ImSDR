# Module interfaces

How sources, demodulators and the baseband recorder connect to the rest of ImSDR. The reasons behind the threads, queues and streams are in [architecture.md](architecture.md).

This file describes the current state, not its history. When an interface changes during implementation, change it here too.

Everything here is implemented, except for what is marked as "later".

## Overview

A module has two halves in separate libraries:

| Half | Knows about | Never includes |
|---|---|---|
| **Module**, e.g. `RadioModule` | Samples, settings, files, audio | ImGui, SDL, Vulkan |
| **Panel**, e.g. `RadioPanel` | Its module and ImGui | Anything that processes samples |

The module works without its panel, so tests and the engine need no window.

```
main thread                              module's own thread

RadioPanel --SetSettings()--> RadioModule ==TripleBuffer==> RadioProcessor <-- StreamReader <-- source
           <---Status()------             <=TripleBuffer===                 --> audio queue, RecordingWriter
```

**The thread rule:** everything in this document is called on the main thread and returns at once, unless a comment says otherwise. Work that takes time is started by the call, and its result shows up in the status. Starting a run allocates the memory for its blocks, which takes about 10 ms at 20 MS/s, and opening a file reads its metadata.

**The frame rule:** the engine calls `Update()` on every module once per frame, before the UI is drawn. Only `Update()` fetches a new status. Everything else reads what it fetched, so all parts of the UI show the same values within a frame, and getters can be `const`.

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
- **Status** travels back. Status structs contain no `std::string`, because the processing thread would have to allocate. Text goes into a `base::FixedString<N>`, or a fixed array such as those of `dsp::RdsText`.
- **One-shot actions**, such as a jump in the player or a press of REC, are a counter plus an argument in the settings message. The module acts when the counter changes, so nothing happens twice.

### Blocks and streams

A **run** lasts from one start of the source to its end. Changing the sample rate or decimation ends the run and begins another, so both are fixed within a run. So does tuning an RTL-SDR across 26.5 MHz, although both stay the same then.

```cpp
namespace dsp
{

// Between the tuner and the antenna
struct Converter
{
	enum class Mixing { None, SdrPlusLo, SdrMinusLo, LoMinusSdr }; // how the RF is calculated

	Mixing mixing = Mixing::None;
	double loFrequency = 0; // Hz

	double ToRf(double tunerHz) const;
	double ToTuner(double rfHz) const;
	bool IsMirroring() const; // LoMinusSdr
};

enum class SampleFormat { Ci8, Cu8, Ci16, Cf32 };

// Fixed for a whole run
struct StreamInfo
{
	SampleFormat format = SampleFormat::Cf32;
	double sampleRate = 0;   // Hz
	int maxBlockSamples = 0; // no block of the run is longer
	int decimation = 1;
	float effectiveBits = 8;
};

struct BlockInfo
{
	uint64_t firstSample = 0;   // running count since the run started
	double centerFrequency = 0; // Hz, RF at the antenna
	std::chrono::system_clock::time_point time; // when the first sample was received, not when a file is played
	bool retuned = false;       // the first block after the tuner got another frequency, see "Tuning"
	bool readjusted = false;    // the first block after another gain or filter, if the source has an IQ balancer
	bool samplesLost = false;   // the hardware lost samples around here; how many is unknown
	bool jumped = false;        // the user moved the player to another position before this block

	// What the recorder needs for its metadata
	bool dcBlocked = false;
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

enum class RunEnd
{
	Stopped,   // the source stopped, failed or was disconnected
	Restarting // only something changes that can't during a run, such as the sample rate: another run follows
};

// What a consumer reads, in this order for every run: Started, any number of Blocks, Ended.
// If the run that should follow Ended with Restarting can't start, a second Ended says Stopped.
// A consumer may hold two blocks at once, and has to let go of those of a finished run before it reads on.
struct StreamItem
{
	enum class Kind { Nothing, Started, Block, Ended };

	Kind kind = Kind::Nothing;
	StreamInfo stream;            // Started
	BlockRef block;               // Block
	RunEnd end = RunEnd::Stopped; // Ended
};

// Counts only what was lost because this queue was full
struct QueueHealth
{
	float fill = 0;         // 0 to 1
	uint32_t gaps = 0;      // since the run started
	double lostSeconds = 0; // in all gaps together
	double longestGap = 0;  // seconds
};

// A consumer's connection to one stream. It lasts over many runs, and has a new queue for each.
class StreamReader final : public base::RefCounted
{
public:
	explicit StreamReader(std::chrono::milliseconds queueDepth); // but always at least four blocks

	StreamItem Read();          // consumer's thread: waits; Nothing after Wake()
	StreamItem TryRead();       // consumer's thread: never waits; Nothing if there is nothing to read
	void Wake();                // any thread
	QueueHealth Health() const; // any thread
};

// One producer at a time, any number of consumers
class BlockStream final
{
public:
	void Add(base::Ref<StreamReader> reader); // joins a run that is already going, unless its end was announced
	void Remove(const StreamReader& reader);  // it can still read the blocks it has, then Ended

	// Before the producer starts: allocates the queues and their blocks. The pool has to outlive the run's blocks.
	void BeginRun(const StreamInfo& stream, BlockPool& pool);
	void AnnounceEnd();     // when the producer has been told to end the run
	bool IsRunning() const; // until the end is announced
	uint32_t RunId() const; // of the latest run, 0 before the first one; other for every run of every stream
	void Publish(const BlockRef& block); // producer's thread: never waits
	void EndRun(RunEnd end);             // producer's thread, after its last Publish()

	// Once the producer is finished with the run: lets go of its queues, so that the pool can become idle
	void ReleaseRun();
	// The last run ended with Restarting, but the next one can't start
	void CancelRestart();
};

// The memory for the blocks of one run. Every user reserves as many blocks as it can hold at once, so nobody can use up
// the blocks that the others need. Must live until IsIdle() is true.
class BlockPool final
{
public:
	explicit BlockPool(size_t bytesPerBlock);

	Reservation Reserve(int blockCount); // allocates what isn't there already; given back when it is destroyed
	base::Ref<Block> TryAcquire();       // producer's thread: never waits, empty if somebody holds too many blocks
	bool IsIdle() const;                 // all blocks are back and nobody has any reserved
};

}
```

- **One queue per run:** a queue has one producer, one size and one end. A quick restart can't mix the blocks of two runs, and the queue's depth in seconds is converted with the rate of its run.
- **Restarting:** the source first lets the front-end work off its queue, then ends the run and begins the next. This matters for the Record stream: its producer is the USB thread without decimation, and the front-end with it. If the new run can't start, the source calls `CancelRestart()`.
- **A run that is about to end** takes no more consumers. A source calls `AnnounceEnd()` as it tells its producer to stop or to restart, and whoever comes after that waits for the next run. Otherwise REC, pressed in that moment, would give a file with a few blocks in it and be released again.
- **The end of a run is a flag**, not a block. A full queue can't lose it, so a recording always gets closed.
- **Adding and removing consumers** never disturbs the producer. `Publish()` reads a list of queues that never changes; the main thread puts a new list in its place (`base::Snapshot`), and frees the old list and queue once the producer can't be using them any more. The producer never locks or frees anything. The main thread may have to wait for it, but only for the moment in which it hands out one block.
- **One pool per run and block size.** Every queue reserves its own depth in the pool, plus two blocks that its consumer may have in hand, and the source reserves what its producer needs. A consumer holds at most those two blocks outside its queue.
- **Blocks outlive their run.** A source keeps a pool until `IsIdle()`, and its `IsClosed()` stays false until then, so a consumer may hold on to blocks of a source that is being closed.
- **The spectrum** reads with `TryRead()`, because it runs on the main thread.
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

	// Before StreamStarted(), before each block, and after Wake() and SetInput()
	virtual void ApplySettings() = 0;
	// The only place that may allocate
	virtual void StreamStarted(const dsp::StreamInfo& stream) = 0;
	virtual void Process(const dsp::Block& block) = 0;
	// So many are missing before the next block, wherever they were lost
	virtual void SamplesLost(uint64_t count) = 0;
	// Also when the module closes or changes its input: that counts as Stopped.
	// After Restarting it comes a second time, with Stopped, if no other run follows after all.
	virtual void StreamEnded(dsp::RunEnd end) = 0;
};

// Owns a StreamReader and a thread, and drives a processor with them
class ProcessingThread final
{
public:
	ProcessingThread(IBlockProcessor& processor, std::string name, base::ThreadPriority priority = Raised);

	void SetInput(dsp::BlockStream* stream, std::chrono::milliseconds queueDepth); // null disconnects
	bool IsChangingInput() const; // until the blocks of the input before are worked off
	void Wake();                                                                   // settings changed
	void Close();                                                                  // finish the queued blocks, then end
	bool IsClosed() const;
	uint32_t InputRunId() const;                                                   // 0 without an input
	dsp::QueueHealth Health() const;                                               // of this input
};

}
```

- `ProcessingThread` compares sample counts, so no module has to detect gaps itself.
- Every thread calls `base::SetUpCurrentThread()` with its name and priority as it starts. `platform/` installs the function behind it; without one, as in tests, it does nothing.
- `SetInput()` makes a new `StreamReader`. The thread finishes the old one first.
- `SamplesLost()` comes with the next block. What is lost at the very end of a run, because the queue was full, is only in `Health()`.
- `StreamStarted()` prepares everything any setting could need, such as filters of the greatest length, the chains of all radio modes and buffers for `maxBlockSamples`. Switching the mode later allocates nothing.
- `ApplySettings()` can come while no run is going, for example when a label changes.

## Common to all modules

```cpp
namespace modules
{

// How much of a state is loaded: see LoadState()
enum class StateUse { Session, Bookmark, NewModule };

class IModule
{
public:
	virtual ~IModule() = default;

	virtual std::string_view TypeId() const = 0; // "radio", "hackrf": stored in files, so it never changes
	virtual std::string Label() const = 0;       // "Radio 2", "HackRF One"

	virtual void Update() = 0; // once per frame, also while closing: fetches the latest status

	// Everything the module's UI can set except frequencies, as JSON. Loading works while the module runs.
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
	std::filesystem::path recordingFolder; // the default, before the user picks another one
	std::filesystem::path basebandFolder; // the same for the baseband recorder
	io::RecordingFileOpener openRecordingFile = io::CreateRecordingFile; // tests give a fake disk
};

}
```

- `Label()` names the module where its panel can't: in the status bar's tooltip, in file names, and in the list of unfinished recordings while quitting, when the panel is already gone.
- `LoadState()` reads into a fresh settings struct and takes it over only if all of it is valid. A missing field therefore gets its default and not the current value, and a failed load changes nothing.
- `LoadState()` with `StateUse::Bookmark` changes only what `SaveBookmarkState()` holds, which is what it takes to receive the signal again: a radio's mode and the settings of that mode, the decoder's grid, or the width of the slice. So a click on a bookmark changes neither the volume, nor the recording folder, nor how the other modes are set up.
- `LoadState()` with `StateUse::NewModule` is for a demodulator that the user adds, with the state of another one of its kind. The module takes over how the user likes it set up: for a radio the filter, the grid, the detector, the AGC and the other options of every mode, and the recording settings. It leaves alone what belongs to one instance or one signal: label, volume, mode, squelch and CTCSS tone.
- Frequencies are stored by the engine, next to the module's JSON, and nowhere else. A bookmark stores the whole `Band`: the list needs it without creating a module, to grey out what is out of reach.
- Whether a module is recording isn't part of its state. ImSDR never starts recording by itself after a restart.

### Tuning

Radios, decoders and the recorder's slice look and behave the same in the spectrum and on the second dial.

```cpp
namespace modules
{

// Edges are offsets from the centre: 300 and 2700 Hz for USB, -2700 and -300 Hz for LSB
struct Band
{
	double center = 0; // Hz, RF
	double lowEdge = 0;
	double highEdge = 0;
	// Hz, to both sides of the centre: what is further out may be cut off by the end of the span
	double neededReach = std::numeric_limits<double>::infinity();

	Band Needed() const; // the part that has to stay inside the span
	// The nearest one to the wanted centre with which the band lies inside the range, or only its centre if it is too
	// wide. The span rule and the view of the spectrum both place bands with it.
	double NearestCenter(double wanted, const FrequencyRange& range) const;
};

enum class BandEdge { Low, High }; // Low is the one at the lower frequency

class ITunable
{
public:
	virtual ~ITunable() = default;

	virtual Band GetBand() const = 0;
	virtual void SetCenter(double hz, const dsp::Converter& converter) = 0; // ignored while CanTune() is false
	virtual double SnapStep() const = 0; // Hz: the grid for a drag or a click in the spectrum
	virtual bool CanSetEdges() const = 0; // false for WFM and the slice
	virtual void SetEdge(BandEdge edge, double offset) = 0; // offset from the centre, limited to what the mode allows
	virtual std::string ShortLabel() const = 0; // on the spectrum's tag, after the number: "USB"
	virtual bool CanTune() const { return true; } // false while tuning would damage a recording, as for the slice
};

}
```

- `AsTunable()` is null for a source and for the recorder in Full mode. The second dial then shows DEMOD and dashes.
- Modules know nothing about the SDR span. The engine keeps every band inside it, see "Span rules".
- A block's centre frequency and the module's own give the offset to mix with, so a module needs no notice of a retune.
- Both come with the converter they were calculated with, and the module compares them at the tuner. Changing the converter relabels everything at once, but blocks from before the change are still in the queues: without this, the offset would be wrong until they are used up.
- A module whose `CanTune()` is false also holds the SDR lock. The converter can't change then, so ignoring `SetCenter()` never leaves a module with an old one.
- While a band isn't entirely inside the span of a block, a radio outputs silence. `RadioProcessor::SpanWidth()` tells the module the width of the running span, so that the panel can say why.
- The level that a meter shows goes through `modules::LevelRelay`: the latest power, and the highest peak since the last frame.
- **Retunes are not exact.** No SDR says which sample is the first on the new frequency. The source marks the first block that arrives after the change with the new frequency and `retuned`. Samples near it may still belong to the old one, for about one USB transfer: with the HackRF 6.5 ms at 20 MS/s and 65 ms at 2 MS/s, with the Airspy 4.1 ms at 12 MS/s and 20 ms at 2.5 MS/s, with the RTL-SDR 5.1 ms at 3.2 MS/s and 17 ms at 0.96 MS/s. The HackRF's source marks another gain or filter in the same way, with `readjusted`. Only the IQ balancer uses that, to measure again, and the Airspy has none.

### Recording

The REC key in a module's header, the red dot in the collapsed sidebar and the warning all use this.

```cpp
namespace modules
{

struct RecordingStatus
{
	enum class State { Off, Armed, Recording, Finishing, Failed };

	State state = State::Off;
	uint32_t requestId = 0; // the press of REC that this state belongs to
	double seconds = 0;
	uint64_t bytes = 0;
	uint64_t bytesWaiting = 0; // not on the disk yet: "38 MB left" while quitting
	uint64_t lostSamples = 0;
	base::FixedString<256> fileName;
	base::FixedString<128> error; // "Disk full, stopped"
};

class IRecordable
{
public:
	virtual ~IRecordable() = default;

	virtual bool CanRecord() const { return true; } // false greys out REC
	virtual void SetRecording(bool on) = 0;
	virtual RecordingStatus GetRecordingStatus() const = 0;
	// Where the next recording goes: a pattern, in which the macros can stand. Part of the module's state, left alone
	// by bookmarks.
	virtual std::filesystem::path RecordingFolder() const = 0;
	virtual void SetRecordingFolder(const std::filesystem::path& folder) = 0;
	// For the folder and the name of the recordings, see "Writing files"
	virtual std::vector<RecordingMacro> RecordingMacros() const = 0;

	// True while a recording needs samples without interruptions: the engine then locks the SDR, see "SDR lock".
	// For the baseband recorder and the decoders of satellites. A pop in a radio's audio does no harm.
	virtual bool NeedsSdrLock() const { return false; }
};

// How a press of REC reaches the processor. Each one is used once, so a recording never restarts by itself.
struct RecordingRequest
{
	uint32_t id = 0; // a new one with every press
	bool on = false;
};

}
```

REC looks pressed while the state is `Armed` or `Recording`.

When a recording ends by itself, because the source stopped or the disk is full, the module's `Update()` sets `on` back to false. It compares `requestId` first, so that a status from before the press can't cancel it.

| Event | Radio | Baseband recorder |
|---|---|---|
| REC pressed while the source is stopped | `Armed`: starts with the first sample after Play | Same |
| Source stops, is unplugged or is switched | The file is finished and REC is released | Same |
| Disk full or another error | `Failed`: the recording stops and REC is released, but keeps the warning colour until the next press | Same |
| Sample rate or decimation changes | The same file continues without the moment in between | Not possible, the SDR is locked |
| SDR retuned | The file continues | Not possible, the SDR is locked |
| Converter changed | The file continues | Not possible, the SDR is locked |
| The user jumps in a played file | The file continues | New capture segment in the same file |
| Samples lost | The file continues | New capture segment in the same file |

### Writing files

Radio and the recorder share the class that writes their files. It has its own disk thread; the file formats themselves are in `io/`.

```cpp
namespace modules
{

// What can stand in the folder and the name of a module's recordings, as "{freq}"
struct RecordingMacro
{
	std::string name; // "freq"
	std::string help; // for the tooltip: "centre frequency: 96.6 MHz"
	// Called on the disk thread, when a file begins. So it uses nothing but the start and what it holds a copy of.
	std::function<std::string(const RecordingStart&)> value;
};

// {date}, {time}, {year}, {month}, {day} and {freq}
std::vector<RecordingMacro> CommonRecordingMacros();
RecordingMacro MakeRateMacro(std::string help);
RecordingMacro MakeTextMacro(std::string name, std::string help, std::string value);

// What the main thread knows when REC is pressed
struct RecordingTarget
{
	io::FileFormat format = io::FileFormat::SigMf;
	std::filesystem::path folderPattern; // "/iq/{year}-{month}"
	std::string namePattern; // "{date} {time} {mode} {freq}"
	std::vector<RecordingMacro> macros; // that can stand in both
	std::string description; // SigMF only: hardware settings and processing, as readable text
};

// What the processing thread knows when a file or a capture segment begins
struct RecordingStart
{
	dsp::SampleFormat format = dsp::SampleFormat::Ci16;
	double sampleRate = 0;
	int frameBytes = 0; // in a file of frames: how long each is
	double centerFrequency = 0;  // Hz, RF
	uint64_t skippedSamples = 0; // lost right before this segment
	std::chrono::system_clock::time_point time; // of the first sample, from its block; the default if it has none

	int BytesPerSample() const;
};

class RecordingWriter final
{
public:
	// Tests open fakes
	static constexpr size_t kPermanentAudioBytes = size_t{256} << 10;

	explicit RecordingWriter(std::string threadName, io::RecordingFileOpener openFile = io::CreateRecordingFile,
		size_t permanentBytes = kPermanentAudioBytes);
	void SetTarget(const RecordingTarget& target); // for the next file

	// Processing thread. None of these wait, allocate or touch a file.
	void BeginFile(const RecordingStart& start); // ends the open file first
	void BeginSegment(const RecordingStart& start);
	bool Write(std::span<const std::byte> samples); // false if the buffer is full or the file failed
	void EndFile();

	void Update(uint32_t runId = 0); // fetches the status, which comes from the disk thread
	const RecordingStatus& Status() const; // requestId and Armed are the module's to fill in
	dsp::QueueHealth Health() const; // with the losses of all files since this run of the source began

	void Close(); // after the processing thread's last call: finishes the open file, then ends the thread
	bool IsClosed() const;
};

}
```

- A file of frames, such as CADU, counts them as samples: `frameBytes` is the length of one, and `sampleRate` says how many come in a second. So the time in the file, the size of the buffer and `lostSamples` are right for it too. `Write()` gets only whole frames.
- The buffer holds 4 s of samples in the format that is written, so a slice needs far less of it than the full span. It is made of pieces of about 1/16 s, from 64 KiB to 8 MiB, the most being for cf32 at 20 MS/s. The disk thread makes them when a file begins, before it opens the file, and frees them once the processing thread has ended the file.
- Four more pieces always exist, as the first samples come before the disk thread has made the others. `permanentBytes` is their size together: 256 KiB for a radio, and 8 MiB for the baseband recorder, whose blocks have up to 1 MiB.
- The processing thread fills a piece and passes it to the disk thread through an `SpscQueue`, and gets empty ones back through another. Both queues have room for every piece, so a push never fails. A piece carries what happens before its samples: the file or a segment begins. An empty piece carries that at once when a spare one is there, so the disk thread hears of a new file before its samples arrive.
- `Write()` takes all the samples or none. A refused block counts as lost, and blocks refused one after another count as one gap, for `Health()` and `lostSamples`. The caller decides what a loss means: Radio's file continues, the recorder begins a segment.
- Two `BeginSegment()` calls without samples between them become one: the later time and frequency, after the gaps of both.
- When the file fails, `Write()` refuses everything until the next `BeginFile()`. The status is `Failed`, with the error, such as "Disk full, stopped", until then too. The module ends the recording when it sees it.
- The status is `Recording` from `BeginFile()` on, `Finishing` from `EndFile()` until the last piece is on the disk, then `Off` or `Failed`. While it is `Recording` and the disk thread hasn't opened the file yet, the name is empty.
- The disk thread flushes the file every second, and brings a WAV header up to date then, so a crash loses at most that and what was in the buffer.
- A module is closed only when its writer is closed too.
- A module's `Health()` covers its input queue and its writer: the fuller of the two, and the gaps of both since the source's run began. A run can have many files, so the writer adds up their losses until `Update()` brings it another `RunId()`. The baseband recorder does the same for its queue, which is a new one with every press of REC.
- The time in the metadata and in the file's name is that of the signal. A slice cut out of a file therefore keeps the time at which it was received.

Between REC and the writer are two classes, one for each thread, that the Radio and the recorder share:

```cpp
namespace modules
{

// What the processing thread says of its recording. Kept while no run is going.
struct RecordingProgress
{
	uint32_t requestId = 0; // the press of REC whose file began last
	bool isOver = false;    // that recording ended by itself, as the run stopped
};

// The main thread's half: the presses, the writer, and the status for the UI
class RecordingSwitch final
{
public:
	RecordingSwitch(std::string threadName, io::RecordingFileOpener openFile,
		size_t permanentBytes = RecordingWriter::kPermanentAudioBytes);

	RecordingWriter& Writer(); // for the processor
	const RecordingRequest& Request() const; // to send to the processor
	bool Set(bool on, const RecordingTarget& target); // true if the processor has to hear of it
	bool IsArmed() const;
	void SetTarget(const RecordingTarget& target); // while armed: folder, name and description can still change
	// True if REC was released by itself. runId: of the source, for the writer's health
	bool Update(const RecordingProgress& progress, uint32_t runId, bool isProcessorClosed);
	RecordingStatus Status() const;
	dsp::QueueHealth Health() const;
	void Close(); // REC can't be pressed any more, and Update() closes the writer once the processor is closed
	bool IsClosing() const;
	bool IsClosed() const;
};

// The processing thread's half
class RecordingFollower final
{
public:
	explicit RecordingFollower(RecordingWriter& writer);

	void Follow(const RecordingRequest& request); // with every new control
	bool ShouldBegin() const; // REC is on and its file hasn't begun: call Begin() with the next block
	void Begin(const RecordingStart& start);
	bool IsFileOpen() const;
	void EndRun(); // ends the file too, and REC has to be released
	const RecordingProgress& Progress() const; // for the processor's status
};

}
```

- `RecordingSwitch::Update()` releases REC when the recording of the current press is over or its file has failed. `Status()` is `Armed` while REC is on and the file of this press hasn't begun yet; once it has, it is the writer's status. A failure stays until the next press. While an older file is still being finished, it shows again as soon as an armed press is taken back.
- `SetTarget()` is called in every `Update()` of a module while it is armed, so the file gets the folder, the name and the hardware's settings as they are when it begins.

The files themselves:

```cpp
namespace io
{

// WAV: 16-bit stereo, as RF64 beyond 4 GB. CADU: the frames of a satellite, one after the other.
enum class FileFormat { SigMf, Wav, Cadu };

struct RecordingFileSpec
{
	FileFormat format;
	std::filesystem::path folder; // made if it doesn't exist
	std::string name; // without the extension and the number that keeps it unique
	dsp::SampleFormat sampleFormat;
	double sampleRate;
	int frameBytes; // CADU only
	std::string description; // SigMF only
};

// Every error is a short text for the user, such as "Disk full"
class IRecordingFile
{
public:
	virtual const std::filesystem::path& Path() const = 0; // of the file with the samples
	virtual std::expected<void, std::string> BeginSegment(const SigMfCapture& capture) = 0; // only SigMF has them
	virtual std::expected<void, std::string> Write(std::span<const std::byte> samples) = 0;
	virtual std::expected<void, std::string> Flush() = 0; // so that a crash keeps what was written
	virtual std::expected<void, std::string> Finish() = 0; // also after an error
};

std::expected<std::unique_ptr<IRecordingFile>, std::string> CreateRecordingFile(const RecordingFileSpec& spec,
	const SigMfCapture& first);

// "{date} {freq}" gives "2026-12-13 96.6 MHz"
std::string ExpandFileName(std::string_view pattern, std::span<const base::Macro> macros);
// The same for each part of a path: "/iq/{year}-{month}" gives "/iq/2026-12"
std::filesystem::path ExpandFolder(const std::filesystem::path& pattern, std::span<const base::Macro> macros);

}
```

- An existing file is never overwritten. The new one gets a number at the end of its name: "Name_2.wav". A SigMF name is taken if either of its files exists. The file is made with `std::ios::noreplace`, so a file that another program makes at the same moment is safe too.
- `SigMfWriter` writes the metadata before the first sample, and again for each segment, through a `.part` file that then takes its place. So it is complete whenever the program stops, and a data file cut off in the middle of a sample can still be read.
- `WavWriter` and `CaduWriter` derive from `FrameFileWriter`, which writes frames of the same length behind a header, or without one as in CADU. Its `Finish()` goes by the size of the file, so after a full disk the file ends with the last whole frame that made it, and the header fits.
- The header of a WAV file always has room for RF64's sizes: a `JUNK` chunk that becomes `ds64` beyond 4 GB (EBU Tech 3306).
- A failed write says "Disk full" when the disk has less than 1 MB left, and "Can't write the file" otherwise.
- `io::GetDiskSpace()` tells how much room a folder has, also one that doesn't exist yet.
- **Macros** stand in the folder and the name of a recording. `base::ExpandMacros()` replaces them in any text, and like `io` it knows none itself: each module registers its own in `RecordingMacros()`, with the text that explains them to the user. So a new one is one entry in its module. The writer asks for their values when a file begins, and fills in the folder and the name with the same ones.

| Macro | Modules | Example |
|---|---|---|
| `{date}`, `{time}` | all | "2026-12-13", "08-30-15 UTC": without colons, which Windows and FAT disks don't allow |
| `{year}`, `{month}`, `{day}` | all | "2026", "12", "13" |
| `{freq}` | all | the RF centre, with only the decimals that it needs: "1703 MHz", "446.00625 MHz" |
| `{rate}` | radio, baseband recorder | the sample rate: "8M" |
| `{mode}` | radio | "WFM" |
| `{label}` | radio, MetOp AHRPT | "Radio 1" |
| `{format}` | baseband recorder | "ci8" |

- The date and the time are those of the first sample, in UTC. For a played file without a time, they are those of the recording.
- Anything else stays as written, also a macro that the module doesn't have. An empty pattern stands for the module's default.
- In a name, characters that a file name can't have on Linux or Windows become "_", and dots and spaces at the end are dropped. The same goes for each part of a folder that has a macro, so a "/" in a label makes no folder. A part without a macro is used exactly as it is, as it may be a folder that exists.
- A folder is split into its parts before the macros are filled in. One that is really called `{date}` can't be used.
- `io::ExistingFolderAbove()` goes up from a pattern to the first folder that exists. The system's dialog starts there, and the recorder's disk meter shows the disk of that folder. A folder that is picked in the dialog replaces the whole pattern.

The files that the player plays:

```cpp
namespace io
{

// What gave the format, the sample rate and the frequency of a recording. It is a guess as soon as one of them is.
enum class MetadataOrigin { Metadata, FileName, Guess, Edited };

struct SigMfMetadata
{
	MetadataOrigin origin = MetadataOrigin::Guess; // the defaults are the guesses
	dsp::SampleFormat format = dsp::SampleFormat::Ci16;
	double sampleRate = 1e6; // Hz
	std::string description;
	std::string hardware;
	uint64_t trailingBytes; // after the last sample in the data file
	std::vector<SigMfCapture> captures; // at least one
};

class BasebandReader final
{
public:
	// Takes the path of the samples or of the metadata. The error is a short text for the user.
	static std::expected<BasebandReader, std::string> Open(const std::filesystem::path& path);
	const SigMfMetadata& Metadata() const;
	const std::string& MetadataProblem() const; // why the metadata file couldn't be used, empty if it could
	uint64_t SampleCount() const;
	void Reinterpret(SigMfMetadata metadata); // reads the same bytes as if the metadata said this
	bool Read(uint64_t firstSample, std::span<std::byte> destination);
};

}
```

- `Open()` begins with metadata that is all guesses, apart from the format of a raw file's extension. A metadata file that can be read replaces it, and `ParseSigMfMetadata()` keeps the guesses where that says nothing. If it is still a guess then, the name of a raw file gives all three values, through `ParseSatDumpName()`. The rules are in architecture.md, under "Files that are played".
- The file dialog lists the files whose extensions `Extensions()` has.
- `SigMfError::isUnsupported` tells metadata that names something that ImSDR can't play, which refuses the file, from a file that is damaged.

### Audio output

```cpp
namespace audio
{

constexpr int kSampleRate = 48'000; // of everything that is sound, also of recordings

struct StereoSample
{
	float left = 0;
	float right = 0;
};

// Calculates the audio that is played next
class IAudioRenderer
{
public:
	virtual void Render(std::span<StereoSample> audio) = 0; // audio thread
};

// The sound card
class IAudioOut
{
public:
	virtual void Start(IAudioRenderer& renderer) = 0;
	virtual void Stop() = 0; // once it returns, the renderer isn't used any more
};

// One radio's way into the mix: a queue that is kept half full
class MixerInput final : public base::RefCounted
{
public:
	void Write(std::span<const StereoSample> audio); // processing thread: never waits, what doesn't fit is dropped
	void SetGain(float gain); // any thread; 0 = muted
	void FadeOut(); // any thread: for good, whatever SetGain() says afterwards, before the input is removed
	float Fill() const; // any thread
};

// Mixes all radios into the one output
class Mixer final : public IAudioRenderer
{
public:
	explicit Mixer(IAudioOut& output); // the output has to outlive the mixer

	base::Ref<MixerInput> AddInput();
	void RemoveInput(const MixerInput& input);
	size_t InputCount() const;
};

}
```

- The audio thread reads the list of inputs through a `base::Snapshot`, as a producer reads its list of queues: it never locks or frees anything.
- `Write()` gets audio at exactly 48 kHz by the clock of the signal, and fits it to the clock of the sound card. A radio doesn't have to know about that.
- A radio calls `Write()` once per block, because the level of the queue is judged by the regular rhythm of the calls.
- A radio whose squelch is closed writes silence, so that its queue doesn't run dry.
- `SdlAudioOut` is in a library of its own, `imsdr_sdl_audio`, so that the modules need no SDL.

## Sources

```cpp
namespace modules
{

enum class SourceState { Unavailable, Stopped, Starting, Running, Stopping };

struct SourceStatus
{
	SourceState state = SourceState::Stopped;
	uint32_t hardwareGaps = 0;     // since the run started
	double longestHardwareGap = 0; // seconds
	base::FixedString<96> device;  // "HackRF One · fw 2024.02.1"
	base::FixedString<128> error;  // why it stopped or can't start
};

struct FrequencyRange
{
	double lowest = 0; // Hz, RF
	double highest = 0;

	double Width() const;
};

// The transport bar under the waterfall
class ITransport
{
public:
	virtual ~ITransport() = default;

	virtual double Duration() const = 0; // seconds
	virtual double Position() const = 0;
	virtual void Seek(double seconds) = 0;
	// The level along the whole recording, from 0 to 1 at evenly spaced points. Empty until it is known.
	virtual std::span<const float> Envelope() const = 0;
};

// A source that plays files. Which one is part of its settings.
class IFileSource
{
public:
	virtual ~IFileSource() = default;

	virtual const std::filesystem::path& File() const = 0; // empty: none
	// Stops what is playing. If the file can't be played, the status says why.
	virtual void OpenFile(const std::filesystem::path& file) = 0;
};

class IIqSource : public IModule
{
public:
	virtual void Start() = 0;
	virtual void Stop() = 0;
	virtual SourceStatus GetStatus() const = 0;

	// Everything the span can be moved over at the moment. While locked, and for the player, only the current span.
	virtual FrequencyRange GetTunableRange() const = 0;
	virtual void Tune(double tunerHz, const dsp::Converter& converter) = 0;

	// The span, known even while no blocks arrive
	virtual double CenterFrequency() const = 0; // Hz, RF: as tuned, or as stored in the file
	virtual double SampleRate() const = 0;      // of the DSP stream, as set

	// While a module records that needs it, refuses every setting that would interrupt the samples
	virtual void SetLock(std::string_view holder) = 0; // the label of that module, empty = not locked

	// For the description of a recording: "HackRF One, LNA 24 dB, VGA 30 dB". The DC block and the IQ balancer are only
	// mentioned if the samples of that stream went through them.
	virtual std::string DescribeHardware(IqStreamKind stream) const = 0; // Dsp or Record
	// What the Record stream will be in the next run, or is in this one. Its rate is 0 while the source has none.
	virtual dsp::StreamInfo RecordStreamInfo() const = 0;

	virtual dsp::BlockStream& DspStream() = 0;
	virtual dsp::BlockStream& RecordStream() = 0;

	// Optional abilities, null when the source doesn't have them at the moment
	virtual IFileSource* AsFileSource() { return nullptr; }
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
	virtual bool PlaysFiles() const { return false; } // then its sources have AsFileSource(), and the user picks a file
	// Why its sources can't play the file, for the user, without opening it in one of them
	virtual std::expected<void, std::string> CheckFile(const std::filesystem::path& file) const { return {}; }
	virtual std::vector<SourceDevice> Devices() const = 0; // the last known list, refreshed in the background
	virtual std::unique_ptr<IIqSource> Create(ModuleContext& context, std::string_view deviceId) = 0;
};

}
```

- `Tune()` takes the tuner's frequency and the converter together, so that a block is never marked with a mix of old and new values. The tuner goes as near to the frequency as it can. The source only uses the converter to mark its blocks with the RF and to undo mirroring. If only the LO changes, the next block has another centre frequency but isn't marked as `retuned`: the samples go on without a break, and no filter has to start afresh.
- `GetTunableRange()` covers what can be received, so it reaches half a span beyond the lowest and highest centre frequency of the tuner. It is in RF, with the converter of the last `Tune()`. See "Tunable range" for what the engine does with it.
- **DC block and IQ balancer** are the same for all sources that have them. Each source's settings have an `IqCorrections`, with defaults of its own, and the source hands it to `SourcePipeline::SetCorrections()`. `IqCorrections::Describe()` writes them into the description of a recording, and the row `CorrectionKeys` switches them in the panel.
- In the player both are off at first, so a file shows what was recorded, and opening a file turns them off again.
- The player can't balance a file that already was when it was recorded, nor a slice, whose images were mirrored around another centre. It knows both from the file's description, `CanBalance()` tells the panel, and the key is greyed out with a tooltip that says why. A correction that is switched while a recording runs isn't in its description, which is that of its start.
- The Airspy R2 has neither: its samples have no DC spike and no mirror images. The RTL-SDR has only the DC block, and its `CorrectionKeys` leave out the balancer.
- The player can't be tuned. It marks its blocks with the RF centre frequency and the time stored in the file, and ignores the converter passed to `Tune()`. If the file has no time, `time` keeps its default value, and recordings made from it have no `core:datetime` and are named by the current time.
- **The player has no pause.** Like any source it only has `Start()` and `Stop()`. `Stop()` ends the run, which also finishes recordings, but keeps the position, and `Start()` goes on from there. The Play key in the top bar and the Play and Stop keys in the transport bar call the same two methods.
- At the end of a file the player stops by itself, unless Loop is on. The next `Start()` then begins at the start of the file.
- A file plays in real time only.
- The player gives a file one centre frequency, the first in its capture segments. Our own recordings have only that one because of the SDR lock, unless the SDR was retuned right before REC.
- A looping file is one continuous signal. Going back to the start isn't marked as a jump, the sample count runs on, and a recording simply continues until the user stops it.
- The centre frequency and the converter belong to the engine, so a source's saved state contains neither.
- Every device keeps its own settings: the engine stores a source's state by `TypeId()` and device id. The PPM correction, for example, is right for one HackRF only.
- The source picker is the only place to switch devices. A source's panel just shows the serial number.
- An SDR's `AdcLevel()` is for the meter in its window, the row `AdcMeter`: the level at the device's converter, before the corrections and the decimation. The front-end measures every block, and the source fetches the result in `Update()`, with the highest peak since the last frame, so that the meter shows even the shortest clipping. The meter ends where the signal clips: at the converter's highest value for the HackRF and the RTL-SDR, and at −3.6 dB of the full scale for the Airspy R2, whose signal clips before the converter. A dashed mark shows how far the peaks should reach at most: 6 dB below the end for the HackRF and the RTL-SDR, and 10 dB for the Airspy R2, which strong stations overload even earlier.
- Whether the HackRF uses an external clock is asked every time the device is opened, so it is known as soon as the device is plugged in.
- "Reset" in the popover of an SDR puts all settings of this device back to their defaults, also those in its window. It leaves the frequency alone, which belongs to the engine.
- Choosing a source that plays files opens the file dialog first, also when that source is already active. The source only changes once a file is picked, and only if it can be played: `Receiver::OpenFile()` asks the provider's `CheckFile()` before it touches anything, and returns why if it can't. `ui::OpenRefusedDialog` tells the user, for a file from the file dialog and for one on the command line. A file that breaks between the check and the opening is an error of the player's status. Opening the file that is already open reads it again. Another file stops the source like another source does, so it also ends a recording.
- The user can edit the sample format, rate and centre frequency of a file in the player's popover. The first edit puts all three, `FileValues`, into the settings, and `BasebandReader::Reinterpret()` puts them in place of the file's own, with the origin `Edited`. The rate can be typed from 1 kS/s, but a file's own can be lower, down to 1 S/s, and stays when another value is edited. Opening a file forgets the edited values, also when it is the same file again. So does `SetSettings()` without them, such as a session's: it stops the source and reads the file again. The popover has no other way back to the file's own values. An edit restarts the run where it was, like a change of decimation.
- `Metadata()` tells the panel what is played and what gave it. As long as the values are guesses, `Warning()` says so in the header. What was wrong with a metadata file is the status's error until the next `Start()`.
- A file without samples, also one that an edit makes too short, can't be played: `Start()` refuses it, and the status says "The recording is empty".
- The player's envelope, for the transport bar, comes from a thread of its own (`FileEnvelope`), which reads short pieces spread over the whole file. It reads the file again when the format is edited.
- The transport bar shows while the active source plays files, greyed out until it has one. Its Play key only starts, the scrub bar calls `Seek()`, and the eject key goes back to the first SDR in the source picker; without one it is greyed out.
- A new source or a new file is stopped until the user presses Play.
- A source's `Health()` is that of the raw queue in front of its front-end. Samples lost there are missing for everyone, but are counted only there. The source's row in the tooltip adds them to the hardware's gaps.
- **While it is locked**, an SDR refuses changes to the sample rate, decimation, analog filter, centre frequency and PPM correction. Its panel greys them out and names the module that holds the lock. Gains and Bias-T stay usable, also the DC block of the HackRF and the RTL-SDR, the HackRF's Preamp and IQ balancer, and the Airspy's spur suppression. The player refuses changes to the decimation and to its file's format, rate and centre. It can still be corrected, and it can jump: a file can be played again.
- **What every SDR needs is shared**, in `modules/sources/sdr/`. The library for each kind of device is called only on that kind's device control thread, which belongs to the provider (`SdrControl`, as `HackRfControl`, `AirspyControl` and `RtlSdrControl`). It opens and sets up the devices, and looks for new ones once a second.
  - Each source (`SdrSource`) has an `SdrSession` there. The source sends it the whole state it wants in one message, an `SdrRequest`, and the session calls the device only for what differs. The session's report, an `SdrReport`, comes back the same way. The HackRF's also has its loss counter and whether it uses an external clock, which are polled once a second, and the RTL-SDR's the name of its tuner.
  - The device is open only while it receives, so that other programs can use it in the meantime. To show the firmware's version, it is opened for a moment once it is plugged in. That and `ReadFirmwareVersion()` are only for the kinds of device whose `Types` have `kHasFirmware`, so not for the RTL-SDR.
  - `SourceStatus::device` comes from `SdrSource::DescribeDevice()`: the name and the firmware's version, or for the RTL-SDR, "RTL-SDR · R820T tuner".
  - `ApplySettings()` sets everything if the device may not know it yet. For the HackRF and the Airspy that is at the start of every run. The RTL-SDR is slow, so there it is only after the device was opened: another decimation then only stops and starts it.
  - A block counts as received on a new frequency once `ApplySettings()` has returned. A session whose device is there earlier calls `ExpectTuning()` before it tunes, with the time from which blocks get the new frequency. The RTL-SDR's does.
  - Another sample rate or decimation begins a new run. So does another frequency, if `SdrSource::NeedsNewRun()` says that the device can't get there while it receives.
  - Any call that fails ends the run, and the status says which one it was.
  - The Bias-T is never stored, so that it is never on by surprise. `SdrSource::SaveState()` writes it as off, and `LoadState()` ignores it and leaves it as it is, which in a new source is off, also when the JSON says it is on. So the settings of every kind of SDR have a `biasTee`. If a device keeps the voltage on after a run (`kKeepsBiasTee` in its `Types`), `SdrSession` switches it off, however the run ended.
  - Most RTL-SDRs have the same serial number (`kHasUniqueSerialNumbers` is false), so they can be swapped unnoticed. So once one was plugged in or unplugged (`SdrControl::ChangeCount()`), `SdrSource` switches the Bias-T off in its settings as soon as nothing is received: the next run may be with another stick and another antenna.
  - The library sits behind interfaces that are derived from `ISdrLibrary` and `ISdrDevice`: `IHackRfLibrary` and `IHackRfDevice`, which have nothing that transmits, `IAirspyLibrary` and `IAirspyDevice`, and `IRtlSdrLibrary` and `IRtlSdrDevice`. Tests use fake ones. `RtlSdrLibraryTest` also tests the real `RtlSdrLibrary`, with functions of its own in the place of librtlsdr's.
  - The Airspy R2 is the second kind: `AirspySession` makes IQ of its real samples with `dsp::RealToIqConverter12Bit`, right into the block. They arrive packed at `IAirspyReceiver::ReceivePacked()`, or at `Receive()` if the firmware can't pack. So its ADC meter doesn't use what the front-end measures, but the level of the real samples, which the session hands over with a `LevelRelay`. `AirspySettings` has both gain presets and what the manual mode begins with (`SetAirspyGainMode()`). Another rate or decimation begins a new run. `IAirspyDevice` speaks of the rate of the span, and `AirspyLibrary` turns that into what libairspy expects; it also switches on USB packing. `AirspyFirmwareHasRate()` knows that old firmware lacks 12 and 6 MS/s: the panel then warns with "firmware too old", and a run at such a rate ends with an error that names the version needed. `AirspySettings::filterWidth` is what the user wants, or 0 for Auto, and stays the same at a rate that doesn't have it. `AirspyFilterWidth()` gives the width that follows from the settings, `AirspyFilterWidths()` those that the user can choose at a rate and decimation, and `AirspyFilterStep()` the tuner's step for one. `IAirspyDevice::SetFilter()` only counts while it receives, so the session calls it after every `Start()`. A new filter doesn't begin a new run. With decimation, the device is tuned lower than the source by `AirspyKeptCenter()`, which `AirspySession` subtracts from its frequency and the front-end shifts back. Only these two know: everyone else gets the frequency of the centre that is kept. In the panel, the row of the filter shares its layout with those of the LNA and the mixer: a slider, and an Auto key at its end. `AirspySettings::suppressesSpurs` is what the user wants, and stays as it is where `CanSuppressAirspySpurs()` says that the rate has no pattern to subtract. The session's control thread hands it over in an atomic flag, which libairspy's thread reads once per transfer: each piece then goes through a `dsp::PatternSuppressor` right after the conversion, while it is in the L1 cache. The suppressor is told of samples that libairspy lost and of transfers for which there was no block.
  - **The RTL-SDR:** librtlsdr has no thread of its own, so `IRtlSdrDevice::Start()` begins one, and `Stop()` ends it. `IRtlSdrReceiver::Receive()` gets the time at which a transfer arrived, as `RtlSdrLossMeter` needs it, and tests can say what time it is. A loss counts as a gap of the hardware (`SourceStatus::hardwareGaps`). `IRtlSdrDevice::WakeUp()` makes the harmless call that the device needs after a pause. All others make it by themselves, and `RtlSdrSession` only calls it so that it doesn't count as a part of the time that tuning takes. `IRtlSdrDevice::Tuner()` names the tuner and tells whether the device has an upconverter for HF. If not, `RtlSdrSession` switches to direct sampling below `kRtlSdrLowestTunerFrequency`, `RtlSdrSource::NeedsNewRun()` begins a new run there, and `IsDirectSampling()` tells the panel that gain and filter do nothing. `MirroredRange()` tells it which part of HF shows up mirrored where the source receives, in RF. Until the device was opened for the first time, the source takes it for one without an upconverter. `RtlSdrLibrary::Open()` refuses a device whose tuner `IdentifyRtlSdrTuner()` doesn't know. `RtlSdrSettings` has the gain in tenths of a dB, as librtlsdr counts, and only a DC block: `IqCorrections` would offer the IQ balancer too, and the samples have no mirror images.
  - `SdrSession`, `SdrSource` and `SdrProvider` are templates over a struct that names what one kind of device has: its settings, its report, its interfaces, its name and the range of its tuner (`HackRfTypes`, `AirspyTypes`, `RtlSdrTypes`). What it does differently is in virtual methods, so a kind of device adds only how its settings become calls, what is locked, and what its samples are. Most of both templates is in an `.inl` file, which only the device's own .cpp files include.
- A device that is unplugged while it receives ends the run, and its source becomes `Unavailable`. Once it is back, the source is `Stopped`.
- All sources share `SourcePipeline`: block pools, front-end thread and both streams. `SdrSource` and `SdrSession` use it like this, and so does the player:
  1. `BeginRun()` on the main thread allocates everything. Then the source starts its producer. With decimation, `keptCenter` says which part of the span is kept, if it isn't the middle: the distance of its centre from that of the span, in the samples as received, so before the front-end turns a mirrored span upright. An SDR overrides `SdrSource::KeptCenter()` for it.
  2. The producer takes a block with `TryAcquire()`, fills it and calls `Publish()`, and at the end `EndRun()`.
  3. `AnnounceEnd()` goes with every request to the producer to end the run.
  4. `Update()` sees that the front-end is finished too, frees the run, and `CanBeginRun()` is true again.
  - `RecordStreamInfo()`, a static function, tells what the Record stream of a run would be, so that a source can say it without one.
- A source that restarts does this twice, and calls `CancelRestart()` if the second run can't begin.

## Demodulators

```cpp
namespace modules
{

class IDemodulator : public IModule
{
public:
	virtual int Number() const = 0;                         // on the spectrum tag and the collapsed sidebar's icon
	virtual std::string Title() const = 0;                  // "RADIO 1": of its window, and beside the dial that tunes it
	virtual void SetInput(dsp::BlockStream* dspStream) = 0; // null: no source
};

struct DemodulatorType
{
	std::string_view typeId; // "radio"
	std::string_view name;   // "Radio"
	std::string_view hint;   // "FM AM SSB CW", in the add menu
	std::unique_ptr<IDemodulator> (*create)(ModuleContext& context, int number);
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

The engine gives a new demodulator the lowest number that no other one of its type has. It never changes while the module is open, and is saved with the session. Without a label of its own, a module is called by its type's name and number: "Radio 2".

## Baseband recorder

There is exactly one, so `BasebandRecorder` is a plain class that implements `IModule`, `IRecordable` and, in Slice mode, `ITunable`. The engine owns it. Its `SetInput(IIqSource*)` gets the whole source: Full mode takes the Record stream, Slice mode the DSP stream. The source can also be the player, to cut a slice out of a recording, decimate it or convert its format. The recorder needs no code of its own for this.

```cpp
namespace modules
{

enum class BasebandCapture { Full, Slice };
enum class BasebandFormat { Native, Ci16, Cf32 };

inline constexpr std::array kSliceWidths = {500'000, 1'000'000, 2'000'000, 4'000'000, 8'000'000}; // Hz

struct BasebandSettings
{
	int version = 1;
	BasebandCapture capture = BasebandCapture::Full;
	int sliceWidth = 1'000'000; // one of kSliceWidths
	BasebandFormat format = BasebandFormat::Native;
	std::filesystem::path recordingFolder; // empty: the default
	std::string recordingName = kDefaultBasebandName; // "{date} {time} {rate} {freq}"
};

// The samples of a slice: cf32 at the rate of its width, and more precise than the span
dsp::StreamInfo SliceStream(const dsp::StreamInfo& span, int width);
// Whether the samples come just as a source has received them, so neither from a slice nor decimated
bool IsAsReceived(BasebandCapture capture, const dsp::StreamInfo& stream);
// What a file gets that is recorded from this stream
dsp::SampleFormat RecordedFormat(BasebandFormat format, const dsp::StreamInfo& stream, bool isAsReceived);

class BasebandRecorder final : public IModule, public ITunable, public IRecordable
{
public:
	explicit BasebandRecorder(const ModuleContext& context);

	void SetInput(IIqSource* source); // the active one
	const BasebandSettings& Settings() const;
	void SetSettings(const BasebandSettings& settings);
	dsp::StreamInfo Stream() const; // what would be recorded now
	bool IsAsReceived() const;
	dsp::SampleFormat FileFormat() const;
	bool IsSliceTooWide() const; // for the span

	// ... IModule, ITunable and IRecordable
};

}
```

- **It is connected only while REC is on,** so that its queue, 250 ms deep, takes no memory otherwise. Right after a release, the next press waits until the blocks of the last recording are worked off: a file that began with those would also end with them. Switching between Full and Slice changes the stream of an armed recording.
- **Native** copies the bytes as received. A slice or a decimated stream has none of its own, so it becomes ci16, or cf32 if it has more than 14 effective bits. ci16 made from floats has 1.0 at 16384.
- **The slice** is cut out with `dsp::DownConverter`, like a radio's channel. Its sample rate is its width, and the inner 90% of it are free of folded signals, as with any decimation.
- **The slice is an `ITunable`**, which the engine keeps inside the span with those of the demodulators. `AsTunable()` is null in Full mode, so that it neither shows nor can be tuned then. The engine still moves it along: with the offset lock at its distance, and otherwise to the middle of the span rather than to its edge, where it would surprise the user later.
- **If the slice is wider than the span**, `CanRecord()` is false, and an armed recording is released.
- **A block that doesn't hold the whole slice** is skipped like lost samples. That happens right after a retune, and in a played file whose centre moves.
- **A mirrored stream** is turned upright: `dsp::SwapIq()` swaps I and Q of the raw bytes, without a conversion.
- **A capture segment begins** after samples that were lost, in the hardware, in the recorder's queue or because its disk was too slow, and after a jump in a played file. `core:global_index` counts what the recorder itself lost; the hardware doesn't say how many samples it loses. A retuned block begins one too: the lock allows no retune, but one from just before the press of REC can still be on its way.
- **Every end of a run ends the file,** because a file has one sample rate. With another source, an armed recording is released, and a running one is finished with what is still queued. The processor hears of a release only if there is no such file: it would end the file at once, and REC would stay on for good, as only the end of a run releases it.
- **Once it is closed,** it takes no input any more. The source waits until all its blocks are back, so one that lay in the queue of a closed recorder would keep the app from quitting.
- **The description** is the source's `DescribeHardware()` with the decimation: "HackRF One, LNA 24 dB, VGA 30 dB, DC block, IQ balancer; RF = SDR + 9750 MHz; decimated by 4; cut out of a span of 2 MHz". The player looks for "IQ balancer" and "cut out of a span of" in it.
- **A bookmark of a slice** sets its width and switches to Slice. The format, folder and name stay, and the engine sets the frequency.

- **While it records**, it needs the SDR lock, and its own capture mode and format and the slice's width and frequency are locked too. Folder and Name only count for the next file, so they stay usable. A stray click or drag can't damage a long recording.
- **One condition decides all of this:** REC is on, and the source is starting or running. `NeedsSdrLock()` and `CanTune()` both return it, so the two locks always start and end together. It looks at what the main thread has asked for, not at the status, so there is no moment after the press in which something could still be changed. While the recording is only armed, everything can be.
- **The recorder enforces its lock itself.** `SetCenter()` is ignored, `SetSettings()` keeps the locked fields as they are, and `LoadState()` fails. The UI only shows it: a padlock on the dial, greyed out controls, and a slice that can be selected but not dragged in the spectrum.
- **The processing thread knows nothing about the lock,** but it keeps the slice of an open file where it is. Once the source has stopped, the slice can be moved again, while the last blocks of its file are still in the queue.

## Panels

```cpp
namespace modules
{

class IModulePanel
{
public:
	virtual ~IModulePanel() = default;

	virtual std::string Title() const = 0; // "RADIO 1"
	virtual std::string Warning() const { return {}; } // in the header, in the warning colour: "span too narrow"
	virtual std::string Summary() const { return {}; } // in the header while folded, if it has nothing else to show
	// In the header for a recording that is armed, goes on or is being finished: "armed", "03:41 · 4.4 GB"
	virtual std::string DescribeRecording(const RecordingStatus& recording) const;
	virtual bevel::IconPainter RailIcon() const = 0; // its key in the folded sidebar: an antenna, a wave
	virtual bool HasNumber() const { return true; }  // whether that key shows the number of a demodulator
	virtual void DrawBody() = 0;
	virtual bool HasSettings() const { return false; } // whether the header has a cog
	virtual void DrawSettings() {}                     // the content of the cog's popover
};

// Shows the latest symbols of a digital signal as dots
class IConstellationView
{
public:
	virtual ~IConstellationView() = default;

	// Symbols that were received together, 4096 at most. The last four batches are shown, the older the fainter.
	virtual void AddBatch(std::span<const std::complex<int16_t>> symbols) = 0;
	virtual void Clear() = 0;
	// Once per frame, into a square of the window that has its top left corner at min. reach: the value of the real or
	// the imaginary part at its edges.
	virtual void Draw(ImVec2 min, float size, float reach, ImU32 color) = 0;
};

// What a panel asks of the window that it is in, for what needs the operating system, the GPU or the rest of the
// receiver
class IPanelHost
{
public:
	virtual ~IPanelHost() = default;

	// Lets the user pick a file for this source, which plays files and is the active one. Picked, it is opened.
	virtual void AskForFile(const IModule& source) = 0;
	// Lets the user pick the folder for the recordings of this module, which is recordable. Picked, it is set.
	virtual void AskForRecordingFolder(IModule& module) = 0;
	// For the screen, with "~" for the home folder: "~/ImSDR/Recordings"
	virtual std::string DescribeFolder(const std::filesystem::path& folder) const = 0;
	// Of what the user has typed: the reverse. Empty for an empty text, and in the home folder unless it says another.
	virtual std::filesystem::path ParseFolder(std::string_view text) const = 0;
	virtual std::unique_ptr<IConstellationView> CreateConstellationView() const = 0;
};

using PanelFactory = std::unique_ptr<IModulePanel> (*)(IModule& module, IPanelHost& host);

class PanelRegistry final
{
public:
	void Add(std::string_view typeId, PanelFactory factory);
	std::unique_ptr<IModulePanel> Create(IModule& module, IPanelHost& host) const;
};

}
```

The sidebar draws what all modules share: header, REC key, cog, close key, popover frame and the key in the folded sidebar, with a demodulator's number on it. The MetOp AHRPT decoder shows it only from the second one on. This is in `ui::ModuleWindow`, around a `bevel::DockWindow`; with the sidebar folded, the same window flies out as a popover, as wide as in the sidebar and with the same header, but without the chevron and the close key, which would look like one that closes the popover. A module whose `AsRecordable()` isn't null gets REC, left of the cog, and the window shows its recording as the plate `RecKey` does: the icon tells the state, and the key in the folded sidebar gets a red dot while it records. The header shows one text beside the title, the first of these that there is:

1. the error of a failed recording, in the warning colour, until the next press of REC
2. the panel's `Warning()`, in the warning colour
3. the panel's `DescribeRecording()`, in the accent colour, also while the end of the file is being written: "armed", or the time and the size, "03:41 · 4.4 GB". The MetOp AHRPT decoder says "waiting" while its source runs and no frame has come yet, and has fewer digits, as its title is long
4. the panel's `Summary()`, in muted italics, only while the window is folded. The HackRF, the RTL-SDR and the player have one, and the MetOp AHRPT decoder, whose SNR is wanted without a recording too

Beside a long title, the text moves closer to it before its end is cut off.

`ui/RecordingLook.hpp` has the red and the key, and `modules/panels/RecordingText.hpp` writes times as "03:41", sizes and the time left, for whatever else shows a recording. `ui::PanelHost` implements `IPanelHost`: the source picker opens files, and it shows the system's folder dialog and gives the folder to the module, if that still exists when the dialog closes. Its constellations are `ui::ConstellationView`s, which the GPU draws. So the panels don't link Vulkan, and their tests need no GPU. A panel only draws its own controls, laid out with `bevel::Form`. Rows that several panels have are classes in `modules/panels/`, such as `SampleRateSlider`, `DecimationKeys`, `CorrectionKeys` and `AdcMeter`, `AutomaticSlider` with an Auto key at its end, `FilterSlider`, which is one for the analog filter of an SDR, `SdrDeviceRows` with the serial number, the PPM, a note about the hardware and Reset in the popover of an SDR, `RecordingRows` with the folder and the name of the recordings, both text fields for patterns, whose tooltips list the macros of `RecordingMacros()`, and a key that opens the folder dialog, and `SnapRow` with the grid for tuning in the spectrum. `PlotDrawing.hpp` draws the trace, the grid and the dashed lines of the spectrum, also for the graphs in the panels. `ToMeter()` in `LevelScale.hpp` gives all meters the same scale. A short explanation goes behind a row's control with `Form::Info()`. The spectrum draws the bands from `ITunable`, so no module draws on it.

## Registration

A module never knows about its panel; otherwise it would have to link ImGui. Each module has one function that registers both halves. It lives in the panel's library, which already knows the module:

```cpp
namespace modules
{

void RegisterHackRf(ModuleRegistry& modules, PanelRegistry& panels);
void RegisterAirspy(ModuleRegistry& modules, PanelRegistry& panels);
void RegisterRtlSdr(ModuleRegistry& modules, PanelRegistry& panels);
void RegisterPlayer(ModuleRegistry& modules, PanelRegistry& panels);
void RegisterRadio(ModuleRegistry& modules, PanelRegistry& panels);
void RegisterMetopAhrpt(ModuleRegistry& modules, PanelRegistry& panels);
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

// What every mode has
struct ModeSettings
{
	double lowEdge = 0; // Hz, from the radio's frequency. In LSB those of USB, mirrored.
	double highEdge = 0;
	std::optional<float> squelch; // dB of the full scale, empty = off
};

// The automatic gain of AM, SSB and CW. Slow and Fast are presets of its hang and decay, which differ by mode.
struct AgcSettings
{
	bool isOn = true; // or a fixed gain
	double hang = 0; // s, one of kAgcHangs; always 0 in AM
	double decay = 1; // s, a time constant, one of kAgcDecays
	float maxGain = 100; // dB, 20 to 100
	float fixedGain = 40; // dB, 0 to 100, while it is off
};
enum class AgcSpeed { Off, Slow, Fast }; // the keys

enum class AmDetector { Envelope, Sync };
enum class NoiseReduction { Off, Low, High };

// Kept per mode, so that switching modes brings back the settings used there last. SSB is for USB and LSB.
struct WfmSettings
{
	ModeSettings common{.lowEdge = -100'000, .highEdge = 100'000};
	double deEmphasis = 50; // µs, 0 = off
	bool stereo = true; // while the station sends a pilot tone
	bool rds = true;
};
struct NfmSettings
{
	ModeSettings common{.lowEdge = -6'250, .highEdge = 6'250};
	bool deEmphasis = true; // 750 µs
	std::optional<double> toneSquelch; // Hz: opens only for this CTCSS tone, one of dsp::kCtcssTones
	bool cutSubAudio = true; // below 300 Hz
};
struct AmSettings
{
	ModeSettings common{.lowEdge = -4'500, .highEdge = 4'500};
	AmDetector detector = AmDetector::Sync;
	bool noiseBlanker = false;
	bool autoNotch = false; // it would also take away long notes of music
	AgcSettings agc; // slow
};
struct SsbSettings
{
	ModeSettings common{.lowEdge = 300, .highEdge = 2'700};
	bool noiseBlanker = true;
	bool autoNotch = true;
	NoiseReduction noiseReduction = NoiseReduction::Low;
	AgcSettings agc{.hang = 0.5}; // slow
};
struct CwSettings
{
	ModeSettings common{.lowEdge = -250, .highEdge = 250};
	double pitch = 700; // Hz: the tone that a signal at the radio's frequency gives
	bool peakFilter = true;
	bool noiseBlanker = true;
	AgcSettings agc{.hang = 0.1, .decay = 0.1}; // fast
};

// The current mode's AGC, or null in WFM and NFM. The key that is lit, if any, and what a key sets.
AgcSettings* CurrentAgc(RadioSettings& settings);
std::optional<AgcSpeed> AgcSpeedOf(RadioMode mode, const AgcSettings& agc);
void SetAgcSpeed(RadioMode mode, AgcSettings& agc, AgcSpeed speed);

struct RadioSettings
{
	int version = 1;
	RadioMode mode = RadioMode::Wfm;
	WfmSettings wfm;
	NfmSettings nfm;
	AmSettings am;
	SsbSettings ssb;
	CwSettings cw;

	// Left alone by bookmarks
	std::string label; // empty: "Radio" and its number
	float volume = 0.7f; // 0 to 1, 0 = muted
	std::filesystem::path recordingFolder; // empty: the default
	std::string recordingName = kDefaultRecordingName; // "{date} {time} {mode} {freq}"
	bool recordOnlyWhenOpen = true; // leaves out everything while the squelch is closed, in one file
};

// What the main thread sends to the processor. Only the settings are part of SaveState().
struct RadioControl
{
	RadioSettings settings;
	double frequency = 100'000'000; // Hz, RF
	dsp::Converter converter; // that gave this frequency
	RecordingRequest recording;
};

// What the processor finds in the signal, through a TripleBuffer. Fixed arrays, without std::string.
struct RadioStatus
{
	bool isStereo = false;
	dsp::RdsText rds; // the station's code, name and radio text, in RDS's own characters
	RecordingProgress recording; // kept while no run is going
};

// A stretch of the audio in which the squelch is open, or closed
struct AudioRun
{
	size_t samples = 0;
	bool isOpen = false; // also while the audio fades out
};

// All the DSP of one radio, from the samples of the DSP stream to the audio. Tests call it directly.
class RadioChain final
{
public:
	explicit RadioChain(const dsp::StreamInfo& stream); // the only place that allocates, for every mode

	// offset: the radio's frequency, from the middle of the span. The settings may change from one call to the next.
	std::span<const audio::StereoSample> Process(
		std::span<const std::complex<float>> samples, double offset, const RadioSettings& settings);
	// Of the last call, for a recording: the audio with left and right as real and imaginary parts, and its runs
	std::span<const std::complex<float>> AudioSamples() const;
	std::span<const AudioRun> AudioRuns() const;
	bool IsStereo() const;
	const dsp::RdsText& Rds() const;
	void ForgetStation(); // after the radio was tuned
};

// Connects the chain to the stream, the settings, the mixer and the recording
class RadioProcessor final : public IBlockProcessor
{
public:
	RadioProcessor(base::Ref<audio::MixerInput> output, RecordingWriter& recording);
	void SetControl(const RadioControl& control); // main thread
	dsp::SignalLevel TakeAudioLevel(); // main thread
	double SpanWidth() const; // main thread: Hz, 0 while no run is going
	const RadioStatus& LatestStatus(); // main thread: as of the last block, empty while no run is going

	// ... IBlockProcessor
};

class RadioModule final : public IDemodulator, public ITunable, public IRecordable
{
public:
	RadioModule(ModuleContext& context, int number); // the context has the default recording folder

	const RadioSettings& Settings() const;
	void SetSettings(const RadioSettings& settings); // keeps the copy, hands it to the processor, wakes the thread
	const dsp::SignalLevel& AudioLevel() const; // as of the last Update()
	bool IsSpanTooNarrow() const; // then it is silent
	const RadioStatus& Status() const; // as of the last Update()
	std::string StationName() const; // in UTF-8, without the spaces at the end; empty while there is none
	std::string RadioText() const;

	// ... IDemodulator, ITunable and IRecordable

private:
	RadioControl _control; // the main thread's copy
	RecordingSwitch _recording; // before the thread, which writes to it until it ends
	RadioProcessor _processor;
	ProcessingThread _thread; // last, so that it ends before anything it uses
};

}
```

- `RadioSettings.hpp` also has what the panel and the chain share: `GetFilterEdges` (in LSB negative), the widths of the Filter keys and the edges that each sets, `ResetCurrentMode` and `LimitRadioSettings`, which brings every value read from JSON within the radio's limits.
- `RadioSettingsJson.hpp` names the enums for Glaze. Only .cpp files include it.

- Each mode keeps its own grid in `ModeSettings::snapHz`, one of `kSnapSteps` (`modules/SnapSteps.hpp`): 100 kHz in WFM, 12.5 kHz in NFM, 5 kHz in AM, 10 Hz in SSB and CW. The step "8.33 kHz" of the air band is exactly 25 kHz / 3. `SetBandEdge()` turns a dragged edge into the mode's edges: one edge in SSB, both in the others, and none in WFM.

How a radio records:

- It writes WAV, 16-bit stereo at 48 kHz, from the chain's audio before the volume: 1.0 becomes 32767, through `dsp::ConvertToCi16()`. Muting a radio doesn't mute its recording.
- `SetRecording(true)` sets the writer's target, with the folder, the name pattern and the label, and sends a new `RecordingRequest`. The processor begins the file with the next block, so a press while no run is going arms it. The file has the radio's frequency and the block's time.
- With `recordOnlyWhenOpen`, only the open runs are written: a file with everything left out while the squelch is closed, but with the fade-out at the end of each transmission. The file begins with the press even so, empty until the squelch opens.
- The run's end with `Stopped` ends the file and marks the request as over, so it never starts again. `Restarting` keeps the file open: the next run, mostly at another sample rate, continues it. Retunes, another converter, jumps and lost samples don't concern it: what the writer can't take is lost, and the file goes on.
- `Close()` closes the thread; `Update()` then closes the writer, which finishes the file. `IsClosed()` waits for both, and `Health()` is that of the queue combined with that of the writer, through `QueueHealth::CombinedWith()`.

The panel edits a copy and hands it back:

```cpp
void RadioPanel::DrawBody()
{
	RadioSettings settings = _radio.Settings();
	bool changed = ModeKeys(settings.mode);
	changed |= FilterKeys(settings);
	changed |= VolumeSlider(settings.volume);
	// ...
	if (changed)
		_radio.SetSettings(settings);
}
```

## Example: the MetOp AHRPT decoder

It has the same parts as the radio, and records frames instead of audio:

```cpp
namespace modules
{

struct MetopAhrptControl // main -> processor, through a TripleBuffer
{
	double frequency = 1'701'300'000; // Hz, RF
	dsp::Converter converter; // that gave this frequency
	RecordingRequest recording;
};

struct MetopAhrptStatus // processor -> main, through a TripleBuffer
{
	bool isRunning = false; // blocks are coming in
	bool isSpanNarrow = false; // less of the signal than kMetopAhrptNeededReach is inside
	MetopAhrptReadings readings;
	RecordingProgress recording;
	uint64_t receivedFrames = 0; // in the file of that recording
	uint64_t lostFrames = 0; // between those
	dsp::QueueHealth decoding; // of the windows that wait for the decode threads
};

// What the window shows of the signal
struct MetopAhrptReadings
{
	struct Second { bool hasSignal; float snr; float received; float lost; }; // the last two: shares of the frames

	bool hasSignal = false; // in the last half second
	float snr = 0; // Es/N0 in dB, over half a second
	int receivedBits = 0; // over the last second
	int wrongBits = 0; // on the channel, before any correction
	float correctedBytes = 0; // in each codeword, on average

	std::array<Second, 15 * 60> history; // begins with the first good frame
	size_t seconds = 0;
	std::array<Symbols, 4> symbols; // of the latest windows: that with the number n is at n % 4
	uint32_t batchCount = 0;
};

// Two threads that decode windows, for one chain after the other
class MetopAhrptDecodeThreads final
{
public:
	struct Window { base::AlignedBuffer<std::complex<float>> samples; MetopAhrptDecoder::Result result;
		std::atomic<bool> isDone; };

	void Decode(Window& window); // at most kMostWindows until they are done
	void GiveUp(); // on all windows. Once it returns, none of them is used any more.
};

// All the DSP: from one run of the DSP stream to frames in order
class MetopAhrptChain final
{
public:
	MetopAhrptChain(const dsp::StreamInfo& stream, MetopAhrptDecodeThreads& threads, IMetopAhrptOutput& output);
	void Process(std::span<const std::complex<float>> samples, double offset,
		std::chrono::system_clock::time_point time); // never waits
	void SamplesLost(uint64_t count); // before the next ones, or within the last second if the source is late to know
	void Jump(); // what comes next is from another time
	void Finish(); // decodes what is still there, and waits for it
	dsp::QueueHealth Health() const; // of the windows that wait for the threads
};

// Gets what the chain finds, on the thread that calls the chain
class IMetopAhrptOutput
{
public:
	virtual void TakeWindow(const MetopAhrptDecoder::Result& window, double time) = 0;
	virtual void TakeFrame(const MetopAhrptFrame& frame, uint64_t lostBefore,
		std::chrono::system_clock::time_point time) = 0;
};

class MetopAhrptMeter final;     // makes the readings from windows and frames
class MetopAhrptProcessor final; // IBlockProcessor: chain, meter, recording and status
class MetopAhrptModule final;    // IDemodulator, ITunable, IRecordable

class MetopAhrptDisplay final; // draws a status: SNR, graph, constellation, errors and the count of frames
class MetopAhrptPanel final;   // IModulePanel: the display, the texts of the header and the settings

}
```

- **The chain exists only while a run is going,** as its memory depends on it. `StreamStarted()` makes it, and the first time the decode threads too, which then stay. `StreamEnded()` first has it decode what is left, which still goes into the file.
- **The status is as of the last block.** It has 22 kB, most of it the history, and is published with every block.
- **Between REC and the first good frame** no file exists, and the recording is `Armed`. The SDR is locked already, as long as the source is running, and `CanTune()` is false. Frequency and converter stay as they are until the file is finished, whatever the control says.
- **`Restarting`** continues the file and the history. Any other end finishes the file, releases REC, and the next run begins a new history.
- **`Health()`** combines the queue, the writer and the windows that were thrown away because the decode threads were too slow.
- **The history** shows a dropout only once good frames come again, as until then the satellite may as well have set. 15 minutes without any end it.
- **The display knows only the status,** not the module, so that the tests can show it any state without a signal.

## What the engine does

`engine::Receiver` lives on the main thread and is the only owner of modules. It does everything that involves more than one of them:

- **Active source:** creates it, starts and stops it, and connects the spectrum, the demodulators and the recorder to its streams. There is always one: without any device it is the player. Play pressed while the source is still stopping is remembered, and the source starts as soon as it has stopped.
- **Frequencies:** owns the SDR's tuner frequency, in whole Hz, and the converter, and calls `Tune()`. A new converter leaves the tuner where it is and changes the RF. With the player, it takes the centre frequency from the source instead, and passes an empty converter to all modules: a file already stores the RF. The converter key is greyed out, and the user's choice comes back with the next SDR.
- **Offset lock:** `SetOffsetLock()`. While it is on, `TuneSdr()` also calls `SetCenter()` on everything that can be tuned, the slice included, and shifts it by as much as the SDR's centre has moved. `TuneSdr()` is the only place that does, so what calls `Tune()` for another reason, such as another source, a new converter or `LoadState()`, leaves the bands where they are. A file and the SDR lock stop it along with the tuning. It isn't the SDR lock, which keeps the SDR as it is while something records.
- **Converter presets:** `engine::ConverterPresets` has those that come with ImSDR, which can't be changed, and then the user's own. Picking one only calls `SetConverter()`, and the list marks the one that equals the converter in use. So a preset that is deleted leaves the converter as it is.
- **Demodulators:** adds them by their `TypeId()` in the middle of the span, gives them the new stream when the source changes, and removes them. `TuneBand()` tunes one of them, and the SDR with it as far as it takes; `TuneBandWithSdr()`, for a click in the spectrum and for bookmarks, moves the SDR by as much as the band while the offset lock is on, and is the same as `TuneBand()` otherwise; `MoveBand()`, for dragging in the spectrum, stops at the edge of the span and leaves the SDR where it is. The first two end with it as well, so it is the one place where a band is tuned itself, and `TakeTunedBand()` tells the UI where that was, for the view to follow. `SetBandEdge()` stops a dragged edge there too, also where the module moves the other edge with it, so that the span rule never has to move the centre during the drag.
- **Recorder:** owns the one `BasebandRecorder` (`Recorder()`), and gives it the new source when that changes.
- **Selection:** one module is selected, the active source, a demodulator or the recorder (`Select()`, `IsSelected()`, `Selected()`). A new demodulator is selected. When the selected one is removed, the last one that is left is, or else the source. There is no deselect.
- **Span rules:** keeps every band inside the span, through `ITunable`.
- **SDR lock:** holds it as long as a module needs it, see below.
- **Session:** stores each module as its `TypeId()`, its frequency and the JSON from `SaveState()`, with a demodulator's number and a source's device id. `SaveState()` and `LoadState()` of the receiver are in `ReceiverState.cpp`; what can't be read keeps its default, and `LoadState()` returns what that was and why.
- **Bookmarks:** proposes and applies them, see below.
- **Closing modules:** see below.

Once per frame, before the UI is drawn, the engine

1. calls `Update()` on every module, including those that are closing,
2. passes the SDR lock on to the source,
3. applies the span rules,
4. destroys the modules that are closed. While the app quits, the demodulators stay until the end, for the list of their recordings.

### Span rules

A band can leave the span in many ways: the SDR is retuned, a panel switches to a wider mode or filter, or the sample rate drops. Panels talk only to their own module, so the engine doesn't react to each of these. It checks all bands once per frame:

- **A band that sticks out** is moved inwards until it touches the edge. The SDR stays where it is.
- **A band wider than the span** can't fit. Only its centre is kept inside the span. A radio is silent, and its header says why; the slice can't be recorded.
- **Only `Band::Needed()` counts** for both, and for everything else that places a band in a range: tuning, dragging and bookmarks. For a radio and the slice that is the whole band. MetOp AHRPT needs only the inner ±1.1 MHz of its ±1.87 MHz.

Tuning a demodulator past the edge with its dial, a click in the spectrum or a bookmark retunes the SDR, just enough. The engine tunes both in the same call, so the check finds nothing to correct. With the offset lock, the other bands move along in this call too, and stay inside the span for the same reason.

### Tunable range

The source's `GetTunableRange()` is the only limit for tuning. The engine and the UI don't ask why it is what it is: the hardware's limits, the converter, the SDR lock, or a file that can't be tuned.

- **The span** must stay inside the range. If the range is no wider than the span, the SDR can't be tuned at all. Its dial is then locked, or greyed out with a file, and every Baseband bookmark is greyed out, even one for the current centre frequency.
- **A demodulator's dial** stops where its band reaches the end of the range.
- **A bookmark** is greyed out if its band doesn't fit into the range. The band of a Baseband bookmark is the whole span around its centre frequency.

### Bookmarks

An `engine::Bookmark` has the `TypeId()` of the demodulator, the whole `Band` in RF and the JSON from `SaveBookmarkState()`. `ReceiverBookmarks.cpp` has what the engine does with it:

- **`ProposeBookmark()`** makes one of the selected module: a demodulator, the recorder's slice, or else only the SDR's centre frequency, which is a Baseband bookmark. Its name comes from the module's `ProposeBookmarkName()`. A player without a file has no centre frequency, so there is none of that kind.
- **`ObstacleTo()`** says why one can't be applied at the moment, as a `BookmarkObstacle`. The UI turns it into text. A demodulator that can't be tuned, because it records, takes no bookmark either: that counts as a locked SDR, which it always is then.
- **`Apply()`** gives a demodulator's bookmark to the one of its type that was selected last, or to a new one, loads the state with `StateUse::Bookmark`, tunes it and selects it. With the offset lock on, the SDR moves by as much, except for a band that wasn't in the spectrum before: a new demodulator's, or that of a recorder which was in Full mode. For that, the receiver keeps its demodulators in the order in which they were selected. A slice's goes to the recorder, which switches to Slice. A Baseband bookmark only tunes the SDR.

`engine::BookmarkStore` keeps them, with the places in recordings. The two lists, `ui::SpectrumBookmarks` in the top bar and `ui::PlaceBookmarks` in the transport bar, share their keys and the popover (`ui::BookmarkPopover`). A place is named by the selected module too.

### SDR lock

The SDR is locked while any module's `NeedsSdrLock()` is true: from the press of REC, or from Play if the recording was armed, until REC is released. Several modules can hold the lock at once. The engine asks them and updates the source's lock once per frame and before every tuning request, so no request slips through within a frame. `Receiver::LockHolder()` tells the UI the label of a module that holds it, for "Locked while Baseband records": in the source's window, in the converter's popover, and as the tooltip of the locked dials.

While the SDR is locked:

- **The tunable range** is only the current span. So the SDR can't be retuned, radios can be tuned inside the span, and bookmarks outside it are greyed out, all without a rule of their own.
- **Bookmarks of slices and Baseband bookmarks** are always greyed out, even inside the span, whichever module holds the lock. There is only one SDR and one baseband recorder, so there is never another one to apply them to. This is the one rule for bookmarks that doesn't come from the tunable range.
- **The source refuses** everything else that would interrupt the samples, see `SetLock()`.
- **The module that records** locks its own tuning through `CanTune()`, if that would damage its recording as well. The engine's lock is only about the source.
- **The converter** can't be changed. It belongs to the engine, so the engine refuses it, not the source. The popover still opens, with everything greyed out.
- **Stopping or switching the source,** or opening another file, is still possible, and finishes the recording.

### Removing a module

1. The user presses ×. The sidebar destroys the window with its panel first, as it refers to the module, and then asks the engine to remove the module. The engine calls `Close()`.
2. The engine moves the module to a list of closing modules. Its number is free again.
3. The module works off its queue, writes the file's metadata and closes the file.
4. The engine destroys it once it is closed.

### Quitting

1. The engine saves the session, stops the source and closes all modules, as above.
2. The window stays open until the last one is closed. If that takes longer than 0.3 s and something is still being written, `ui::QuitDialog` shows which recordings are being finished (the plate `Quitting` on the canvas). `Receiver::FinishingRecordings()` lists those that were open or unfinished when `Close()` was called, also of radios that the user had just removed, and they stay in the list once they are done. The meter shows how much of what was left at that moment has been written since.
3. "Quit now", or closing the window a second time (`Window::TakeCloseRequest()`; a signal such as SIGTERM counts the same), ends the process at once, without running destructors: those would wait for the threads. The recordings stay usable, because their metadata is written when they start and a WAV header is kept up to date, but the last seconds may be missing.

### Stopping

When the source stops or is unplugged, the run ends. Open recordings are finished, REC is released, and the modules stay ready for the next start.

## Files

| Where | What |
|---|---|
| `base/` | `TripleBuffer`, `Snapshot`, `SpscQueue`, `FixedString`, `Ref`, `RefCounted`, `SetUpCurrentThread()` |
| `dsp/` | `Block`, `BlockPool`, `StreamReader`, `BlockStream`, `Converter`, front-end |
| `audio/` | `Mixer`, `MixerInput`, `IAudioOut`, `SdlAudioOut` |
| `io/` | The file formats: reading SigMF and raw IQ, writing SigMF, WAV and RF64, recording names; later FLAC |
| `modules/` | The interfaces, `ModuleRegistry`, `ProcessingThread`, `LevelRelay`, `SourcePipeline`, `RecordingWriter`, `RecordingSwitch` and `RecordingFollower` |
| `modules/panels/` | `IModulePanel`, `IPanelHost`, `IConstellationView`, `PanelRegistry`, `SampleRateSlider`, `DecimationKeys`, `AutomaticSlider`, `FilterSlider`, `CorrectionKeys`, `AdcMeter`, `SdrDeviceRows`, `RecordingRows`, `SnapRow`, `PlotDrawing.hpp`, the texts of a recording and of an SDR, `ToMeter()` |
| `platform/` | The window, the file and folder dialog, the home, config and default recording folders (`Folders.hpp`), threads, the memory allocator |
| `modules/sources/sdr/` | What every SDR needs: `SdrControl`, `SdrSession`, `SdrSource`, `SdrProvider` |
| `modules/sources/hackrf/`, `modules/sources/airspy/`, `modules/sources/rtlsdr/`, `modules/sources/player/`, `modules/demods/radio/`, `modules/demods/metop_ahrpt/`, `modules/recorder/` | Two libraries each: `imsdr_hackrf` without ImGui, `imsdr_hackrf_panel` with it |
| `engine/` | `Receiver`, `ConverterPresets`, `BookmarkStore`. Uses the modules, never the panels |
| `app/` | `App` with the main loop, and `SessionFile` |
