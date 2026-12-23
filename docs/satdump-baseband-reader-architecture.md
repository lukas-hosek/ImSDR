# SatDump recordings and other files without metadata: architecture

The baseband player opens raw recordings, such as those of SatDump, without a `.sigmf-meta` file. What it has to know about the samples then comes from the file's name, and what isn't there either is a guess that the user corrects in the player's popover.

The UI is on the canvas page "SatDump recordings · planned", on the plates `PlayerRawFiles` and `OpenRefused`.

## What SatDump writes

Read from [its source](https://github.com/SatDump/SatDump/blob/master/src-core/common/utils.cpp), in the versions 1.0.0 to 1.2.2 and today's master:

- **The name** is the same in all of them: `<date>_<time>[-<milliseconds>]_<rate>SPS_<frequency>Hz`, such as `2026-04-18_08-42-10_6000000SPS_1701300000Hz.cs8`. The time is in UTC. The milliseconds are an option of SatDump. The rate and the frequency are whole numbers.
- **The extension** is the format of the samples. It changed with version 1.2.0:

| Format | ImSDR's name | Since 1.2.0 | Before |
|---|---|---|---|
| 8 bits, signed | ci8 | `.cs8` | `.s8` |
| 16 bits, signed | ci16 | `.cs16` | `.s16` |
| 32-bit float | cf32 | `.cf32` | `.f32` |
| 8 bits, unsigned, which SatDump only reads | cu8 | `.cu8` | `.u8` |

- The samples are I and Q in turn, without a header, and 1.0 is written as 127 or 32767.
- It also writes `.cs32`, `.wav` and `.ziq`. ImSDR doesn't read them, and that stays so.

The recording in `test-recordings/` matches all of this: 14 min 12 s of ci8 at 6 MS/s.

## Where the values come from

The player needs three values: the format, the sample rate and the centre frequency. The first of these that has all three gives the file its state when it is opened:

| State | Has the values if | The popover says |
|---|---|---|
| **Metadata** | The `.sigmf-meta` file with the name of the recording says all three. It is looked for beside a raw file too: `pass.sigmf-meta` for `pass.cs8` | "Read from .sigmf-meta" |
| **File name** | The extension gives the format, and the name has `<rate>SPS_<frequency>Hz` anywhere, so `metop_6000000SPS_1701300000Hz.cs16` works as well. The time is taken if it stands right before the rate, as SatDump writes it | "Read from the file's name" |
| **Guess** | Always | "Values are guesses" |

There is a fourth state, **Edited**, once the user has changed any of the values in the popover. The popover then says "Changed here", as today. Only the current state is kept: the player forgets what the values and the state were before the edit, and opening the file again reads them anew. Only the state Guess has the amber warning, so it goes with the first edit.

A file is a guess as soon as one value is, but what is known is still used: from the metadata, or else the format from the extension. The rest is 1 MS/s and 0 MHz, and ci16 for a `.sigmf-data` file whose metadata doesn't give the format. So `pass.cs16` is played as ci16, and a SigMF file without a frequency keeps its format and its rate. SigMF requires neither a sample rate nor a frequency, so a good metadata file can lack either.

| File | Today | Then |
|---|---|---|
| SigMF with everything | plays | the same |
| SigMF without a rate | refused | plays, "Values are guesses" |
| SigMF without a frequency | plays at 0 MHz, without a word | plays at 0 MHz, "Values are guesses" |
| `.sigmf-data` with metadata that is missing or damaged | refused | plays, "Values are guesses" |
| Raw file with SatDump's name | refused | plays |
| Raw file with another name | refused | plays, "Values are guesses" |
| Metadata that says something ImSDR can't play: real samples, 32-bit integers, 64-bit floats, big-endian, several channels, headers between the samples | refused | refused, with a dialog |
| `.wav`, `.ziq`, `.cs32` and anything else | refused | refused, with a dialog |
| No samples, or a file that can't be read | refused | refused, with a dialog |

A rate below 1 S/s, or a frequency that is no number or above 1 THz, counts as missing, in the metadata and in the name.

Metadata that names something ImSDR can't play doesn't fall back to the name or a guess: the samples would be played as something that they are not.

## When a file is refused

A dialog says why, on the plate `OpenRefused`: the name of the file, the reason, and OK. It is drawn like the one for quitting, in the middle of the window with everything behind it dimmed.

**A refused file changes nothing.** The source from before stays as it was, also an SDR that is receiving or recording. Today the source stops first, and the player's window then shows the reason in place of what the file holds.

| Reason | Text |
|---|---|
| Real samples | "It has real samples (rf32_le), without I and Q. ImSDR only plays IQ." |
| Another type | "Its samples are of type ci32_le. ImSDR plays ci8, cu8, ci16_le and cf32_le." |
| Several channels | "It has 2 channels. ImSDR plays recordings with one." |
| Headers between the samples | "It has headers between its samples, which ImSDR can't skip." |
| A rate above 100 MS/s | "Its sample rate of 250 MS/s is too high. ImSDR plays up to 100 MS/s." |
| Another kind of file | "ImSDR doesn't play .ziq files. It plays SigMF, and raw IQ as .cs8, .cu8, .cs16 or .cf32." |
| Another kind of file, without an extension | "The name of the file has no extension. ImSDR plays SigMF, and raw IQ as .cs8, .cu8, .cs16 or .cf32." |
| No file with the samples | "The file with its samples, band 7.sigmf-data, can't be opened." |
| The file itself can't be opened | "The file can't be opened." |
| No samples | "It has no samples." |

- It comes for a file from the file dialog and for one on the command line, where the source is then the one of the session.
- It doesn't come at startup for the file of the last session, such as one on a disk that isn't there today. The player's window shows the reason, as today.
- Metadata that is only damaged or missing isn't refused, so there is no dialog: the header and the status bar say it.

## Interface

Details are on the plate and in its note.

- **The warning in the header of the player's window**, "Values are guesses", shows in the state Guess and in no other. It uses `IModulePanel::Warning()`, so it also shows while the window is folded.
- **The popover** has the text of the state below its rule. The list of the formats has just the four formats, with the current one selected. Its first entry of today, "ci8 · from SigMF", goes, as there is nothing to go back to.
- **The status bar** says what was wrong with a metadata file, such as "The metadata file is damaged", until Play is pressed. For a raw file, a missing one is no error.
- **The file dialog** shows all of these files, as "Baseband recordings" in place of "SigMF recordings".
- **Long names** break after an underscore. Today SatDump's names break in the middle of a word, "…1701300000H" and "z.cs8", as they have 47 characters and a line of the sidebar has room for 42.

## Code

| Where | Change |
|---|---|
| `io/BasebandReader` | `SigMfReader`, renamed, as it now reads more than SigMF. `Open()` takes any of the files and finds its values and its state. It has the table of the extensions, the only one, from which the file dialog takes its filter too |
| `io/SatDumpName` | New: `ParseSatDumpName()` |
| `io/DateTime` | New: the parser of dates from `SigMfMetadata.cpp`, for both ways to write one |
| `io/SigMfMetadata` | The state. A missing value is no longer an error |
| `modules/sources/player/` | The warning, the texts and the status. One set of edited values in place of three corrections |
| `modules/ISourceProvider` | `CheckFile()`: whether its sources can play a file, and if not, why. The player's opens it with `BasebandReader` and closes it again, which reads only the metadata |
| `engine/Receiver` | `OpenFile()` calls `CheckFile()` before it touches anything, and returns the reason if the file is refused |
| `ui/OpenRefusedDialog` | New: the dialog. `MainView` draws it, except while the app quits |
| `ui/SourcePicker` | The filter of the file dialog, and it hands the reason to the dialog. `App` does the same for the command line |
| `imgui-bevel`, `Paragraph` | A word that is longer than the line breaks after its last underscore that fits |

```cpp
namespace io
{

// What gave the format, the rate and the centre of a recording. A guess as soon as one of them is.
enum class MetadataOrigin { Metadata, FileName, Guess, Edited };

struct SigMfMetadata
{
	MetadataOrigin origin = MetadataOrigin::Guess;
	dsp::SampleFormat format = dsp::SampleFormat::Ci16; // the defaults are the guesses
	double sampleRate = 1e6; // Hz
	// …as today
};

struct SigMfError
{
	std::string text; // for the user
	bool isUnsupported = false; // the metadata is fine, but ImSDR can't play such samples
};

std::expected<SigMfMetadata, SigMfError> ParseSigMfMetadata(
	std::string_view json, dsp::SampleFormat guessedFormat = SigMfMetadata().format);

// What SatDump writes into the name of a recording
struct SatDumpName
{
	double sampleRate = 0; // Hz
	double centerFrequency = 0; // Hz, RF
	std::optional<std::chrono::system_clock::time_point> time;
};

std::optional<SatDumpName> ParseSatDumpName(std::string_view fileName);

class BasebandReader final
{
public:
	static std::expected<BasebandReader, std::string> Open(const std::filesystem::path& path);
	const std::string& MetadataProblem() const; // empty if there is none
	// …as SigMfReader today
};

}
```

- **`ParseSigMfMetadata()`** leaves the guesses where the file says nothing, and sets the state to `Metadata` only if it found all three values.
- **`Open()`** begins with metadata that is all guesses, and a metadata file that can be read replaces it. If the state is still `Guess`, it tries the name, which then gives all three values. The guess for the format is that of the extension, so it stays if the name fails too. No code has to remember which value is from where.
- **`FileValues`**, a format, a rate and a centre, replace `FileOverrides`, which has an optional for each. `PlayerSettings` holds them as `std::optional<FileValues> editedValues`. The panel changes one of the values that are played, and hands over all three.
- **The player** puts them into the metadata of its reader and sets the state to `Edited`. So the panel only looks at that metadata, for the values, the warning and the text. `FileMetadata()` and `PlayedMetadata()` become one `Metadata()`, and the player's copy of what the file said, `_fileMetadata`, goes.
- **The session** keeps the path and the edited values, so an edited file comes back edited. Opening it again with the file dialog forgets them, as today.
- **A recording made from the player** gets the rate and the centre that are played, also if they are guesses.
- **A file that breaks between the check and the opening** is reported in the player's window, as today.
- Nothing changes in the threads, the streams and the DSP.

**A state for each value** was the first design, with "rate unknown" or "centre unknown" in the header. One state for the file needs less code and says enough, as the popover shows all three values anyway.

## Tests

- **`test_io`:** names of SatDump with and without milliseconds, with text around them, cut off, with numbers that are zero, too large or overflow, and with impossible dates. Every row of the table of files above, and metadata beside a raw file, complete and not.
- **`test_modules`:** the player with a raw file: the rate, the centre and the time of its blocks, an override of a guess, and the session.
- **`test_panels`:** the warning in the state Guess only, and how it goes with the first edit. The texts of all four states, and the list of the formats.
- **`test_engine`:** a refused file leaves the source running, and a recording too. The reason is returned.
- **`test_ui`:** the dialog shows the name and the reason, only OK closes it, and the next refused file opens it again.
- **pytest:** a file with SatDump's name, written by Python, gives the same samples as the same data in SigMF. A copy that the recorder makes of it in its native format has the same bytes, with the right metadata.
- **`gui-test`:** the recording in `test-recordings/`, and the same file under another name through a link, compared with the plate.

## Decided

- Metadata that ImSDR can't play stays refused, and a dialog says why.
- A file has one of four states: metadata, file name, guess, or edited by the user. Only the current one is kept, for the file and not for each value. Only the guess has a warning, and it is one message for all values.
- The guesses are 1 MS/s and 0 MHz. Both look like guesses, and 1 MS/s is light on the CPU.
- Corrections are forgotten when the file is opened again, as today. Renaming the file to `…_6000000SPS_1701300000Hz.cs16` keeps them.

**A span around 0 MHz** was tried in the app with a SigMF file without a frequency. It plays normally, and the axis goes below zero. A radio tuned below 0 Hz works too: its dial shows a minus sign, and the wheel, typing and bookmarks take negative frequencies.
