# Folder patterns: architecture

The Folder row of the recordings becomes a text field with a button that opens the system's dialog, and the folder becomes a pattern like the name. The UI is on the canvas page "Folder patterns · planned" (`FolderPattern`). This file has the internals.

## What changes

| Where | Today | Then |
|---|---|---|
| `base/Macros` | | `ExpandMacros()`: replaces macros in a text, and knows none itself |
| `io/RecordingName` | `ExpandRecordingName()` with a fixed struct of fields, `RecordingNameFields` | becomes `io/PathPattern`: `ExpandFileName()` and `ExpandFolder()`, for whatever macros they are given |
| `modules/RecordingMacro` | | a macro of a recording: its name, its help for the tooltip, and its value. Also those that all modules have |
| `modules/IRecordable` | | `RecordingMacros()`: those of this module |
| `modules/RecordingWriter` | fills in `RecordingNameFields`, and uses `RecordingTarget::folder` as it is | fills in the name and the folder with the macros that came with the target |
| `platform/Folders` | `DescribeFolder()` writes the home folder as `~` | `ParseFolder()` is its reverse |
| `modules/panels/IPanelHost` | `DescribeFolder()`, `AskForRecordingFolder()` | and `ParseFolder()` |
| `modules/panels/RecordingRows` | a `ComboBox` | a `TextField` and a `KeyGroup` with one key |
| `bevel::TextField` | at most 63 bytes | the longest text is set in the constructor |
| `bevel::icons` | | `DrawEllipsis`, three dots |
| `bevel::Form` | keys at the end of a row are 24 px tall and stand 6 px behind the control | `Row()` and `KeysAtEnd()` go by the height set with `KeyGroup::SetHeight()`, and can take another gap. The Folder row has a trough as tall as its field, 22 px, and a gap of 2 px; the Auto keys behind sliders stay as they are |

`RecordingRows` and `RecordingWriter` are shared, so Radio, MetOp AHRPT and the baseband recorder all get the change from one place. Only their macros are their own.

## Macros

Three layers, each of which knows only the one below it:

```cpp
namespace base
{
struct Macro
{
	std::string name; // "freq", which stands as "{freq}" in a pattern
	std::string value;
};

// A macro that isn't among them stays as it is written. A value is never searched for macros itself.
std::string ExpandMacros(std::string_view pattern, std::span<const Macro> macros);
}

namespace io
{
// "{date} {freq}" gives "2026-12-13 96.6 MHz", without what a file name can't have
std::string ExpandFileName(std::string_view pattern, std::span<const base::Macro> macros);
// The same for each part of a path: "/iq/{year}-{month}" gives "/iq/2026-12"
std::filesystem::path ExpandFolder(const std::filesystem::path& pattern, std::span<const base::Macro> macros);
}

namespace modules
{
struct RecordingMacro
{
	std::string name;
	std::string help; // for the tooltip: "centre frequency: 96.6 MHz"
	std::function<std::string(const RecordingStart&)> value;
};

// {date}, {time}, {year}, {month}, {day} and {freq}
std::vector<RecordingMacro> CommonRecordingMacros();
}
```

- `base` and `io` know nothing of recordings. Anything else that needs patterns brings its own macros.
- Each module registers its macros in `RecordingMacros()`: the common ones and its own.

| Module | Besides the common ones |
|---|---|
| Radio | `{rate}`, `{mode}`, `{label}` |
| MetOp AHRPT | `{label}` |
| Baseband recorder | `{rate}`, `{format}` |

- A new macro is one entry in one module. The writer, the expansion and the tooltip don't change.
- The tooltip and the recording use the same list, so the tooltip shows exactly the macros that work.
- A value is a function, because most are only known when the file begins: the time of the first sample, the rate, the format. The list goes to the disk thread in `RecordingTarget::macros`, and the writer calls the functions there, in `BeginDiskFile()`. They may use only the `RecordingStart` and what they hold a copy of, such as the label, never the module.
- The writer expands both patterns with the same values, so the folder and the name can't disagree around midnight. Nothing is added to a processing thread.
- For the time of a played file that doesn't have one, the writer puts the current time into the `RecordingStart` that the macros get, as it does today.

## Folders

- `{year}`, `{month}` and `{day}` are "2026", "12" and "13". `{date}` stays "2026-12-13". All are of the first sample, in UTC like `{date}` and `{time}`: so on the first of a month in Prague, a recording made before 1:00, or 2:00 in summer, goes into the last month's folder, where its name agrees.
- The folder is split into its parts **before** the macros are filled in. So a `/` in a label can't make a folder: it becomes `_`, as in a name.
- A part with a macro goes through `ExpandFileName()`, with its rules for characters that Windows doesn't allow, and for dots and spaces at the end. So a label `..` can't lead out of the folder: the part becomes "Recording".
- A part that has no macro, or only unknown ones, is taken as it is. Those rules would otherwise change folders that exist, such as `/mnt/IQ: 2026`, and drop `..`.
- A folder whose real name has a macro in it, such as one called `{date}`, can't be used. That is accepted.
- `CreateRecordingFile()` makes the folder with all its parts already.

## Typing a folder

The settings keep a `std::filesystem::path`, where empty stands for the default, so the session's format doesn't change. `RecordingRows` shows `DescribeFolder()` of the folder in use and sets `ParseFolder()` of what is typed:

| Typed | Set |
|---|---|
| `/mnt/iq/{date}` | the same |
| `~`, `~/iq` | the home folder, `iq` in it |
| `iq/{year}` | `iq/{year}` in the home folder: relative to the folder that ImSDR was started from, it would end up anywhere |
| nothing, or the default folder, also with a slash at its end | empty, so the default |

- `TextField` keeps its own text while it is edited, so what `DescribeFolder()` makes of a half-typed folder doesn't disturb the typing. Once the field is left, it shows the folder in ImSDR's own way.
- As with the name, every key sets the folder, so nothing is lost when the popover closes while the field is edited. Nothing is made on the disk before a recording begins, so a half-typed folder does no harm, except when an armed recording begins at that very moment.
- `~` is resolved as it is typed, by `platform`. The modules, the writer and the session only ever see full paths.
- The field has room for about 23 characters at 1x scale, and `~/ImSDR/Recordings/{year}-{month}` has 33. So Folder and Name have a tooltip in all three panels, with the whole text, a row for each macro with its help, and a last sentence on what happens when a recording begins. `RecordingRows` makes it from `IRecordable::RecordingMacros()`, so no panel has a text of its own for it.
- `TextField` holds 63 bytes, and cuts a longer text when it is edited. That is too short for a path: its constructor gets the longest length, with 63 as the default, and the folder takes 4095, the longest path that Linux has.

## The dialog

`AskForRecordingFolder()` stays as it is. `ExistingFolderAbove()` goes up from the pattern to the first folder that exists, so the dialog starts at the part without macros. The folder that is picked replaces the whole text, also macros at its end such as `{year}-{month}`.

The recorder's disk meter uses the same function through `GetDiskSpace()`. So it shows the disk of the fixed part, which is the right one unless another disk is mounted at a folder that only the macros name.

## Tests

- `test_base`: `ExpandMacros()` with macros made up for the test, unknown ones, braces without a macro, and a value that looks like a macro
- `test_io`: names as today; folders with macros in one part, in several and in none; values with `/` and `..`; parts that stay as they are; a root and a relative `..`; a folder of several new parts is made
- `test_modules`: for each of the three modules, a pattern of all its macros leaves no brace in the name of the file, and the values are right. The writer puts a file into the folder of its first sample's time, not of the clock, and the next one, after midnight, into another
- `test_platform`: `ParseFolder()` by the table above, and as the reverse of `DescribeFolder()`
- `panels`: in all three panels, typing, emptying, the button for the dialog, and the tooltips of Folder and Name with every macro of the module
- `test_ui`: `TextField` with more than 63 bytes
- By hand with the `gui-test` skill: a recording with the user's example, beside the plate
