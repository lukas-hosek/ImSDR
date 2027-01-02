# Folder patterns: plan

Design: the canvas page "Folder patterns · planned" and [folder-patterns-architecture.md](folder-patterns-architecture.md).

**Progress:** all 7 steps done. The user tries it.

## Steps
- [x] **1. Generic macros, and patterns for folders.** `base::ExpandMacros()`, and `io/PathPattern` with `ExpandFileName()` and `ExpandFolder()` in place of `io/RecordingName`. Each module registers its own macros in `IRecordable::RecordingMacros()`, with their help and values, on top of the common ones, which now have `{year}`, `{month}` and `{day}`. `RecordingWriter` fills in the name and the folder with the macros in its target.
  *Tests:* in `test_base`, macros made up for the test, unknown ones, and values that look like macros. In `test_io`, folders with macros in any part, values with `/` and `..`, and parts without a macro that stay as they are. In `test_modules`, each module's macros all work in a file's name and folder, and two recordings on either side of midnight go into two folders, by the time of their first samples.
  *Done:* all 14 test programs pass. The recording either side of New Year 2027 goes into 2026-12/31 and 2027-01/01.
- [x] **2. The controls in imgui-bevel.** `TextField` gets its longest length in the constructor, with 63 bytes as the default, `Icons.hpp` gets `DrawEllipsis`, and the keys at the end of a `Form` row can have a height and a gap of their own. All of it shows in the library's demo, and its own `.claude/CLAUDE.md` is followed.
  *Tests:* in `test_ui`, a text of more than 63 bytes is shown, edited and kept whole, and a field without a length still stops at 63. A key at the end of a row with the field's height has the same top and bottom as the field, stands 2 px behind it, and ends where the row does. Without a height and a gap of its own, it stays at 24 px and 6 px.
  *Done:* all tests pass, and the demo builds without warnings. The key is level with the field at scales of 1, 1.25, 1.5 and 2.
- [x] **3. The Folder row.** `platform::ParseFolder()`, `IPanelHost::ParseFolder()`, and the field with its button in `RecordingRows`, so in Radio, MetOp AHRPT and the baseband recorder. Folder and Name get a tooltip in all three, made from the module's macros, with the help of each.
  *Tests:* in `test_platform`, `~`, relative and absolute folders, and the way back through `DescribeFolder()`. In `panels`, for each of the three: typing, emptying the field for the default, the button that asks for the dialog, and the tooltips of Folder and Name with every macro of the module. With the `gui-test` skill: the row beside the plate, a folder picked in the dialog, and a radio recorded with folder `~/ImSDR/Recordings/{year}-{month}` and name `{time} {mode} {freq}`.
  *Done:* the tests of `panels`, `ui` and `platform` pass. In the nested display, the row looks like the plate in all three places, and the tooltips list each module's own macros. A folder from a stand-in for the dialog shows in the field. The radio's recording of a file dated 2026-01-01 went to `Recordings/2026-01/12-00-09 UTC WFM 100 MHz.wav`. The system's real dialog is a check for the user.
- [x] **4. Documents and the code of the long run.** architecture.md, interfaces.md, the README and the `gui-test` skill. In `tests/long_run`, `_pick_folder()` uses the button instead of the list, a new action types a pattern, and `recordings.py` also finds, checks and deletes recordings in folders below the known ones.
  *Tests:* all tests, also with `--preset thread` and `address`. `recordings.py` on a folder with recordings in subfolders, without a run.
  *Done:* all tests pass in the normal build and with both sanitizers. `recordings.py` checks and deletes recordings two folders down, leaves an open one alone, and reports a broken and a stray one. The two actions of `user.py`, picking and typing a folder, work on the recorder's row in the app.
- [x] **5. Review** of the whole branch by the `reviewer` agent.
  *Done:* it found no bugs in the feature, and four small things, all fixed:
  - 16 workers for the Python tests were no faster than 8 (82 to 85 s against 77 s) and took up to 19.5 GB instead of 12: now at most 8
  - The tests of the tooltips didn't check the whole pattern in the first line, nor the sentences that only Folder or only Name has. They do now, and fail without either
  - No test recorded with all macros of a module in the folder and the name. Now there is one for each module
  - The default folder typed with a slash at its end was kept as a folder of the user's own
- [x] **6. New demodulators take over the settings of the last one.** Added after the review, at the user's wish: removing a radio lost its folder and its name. The user also wanted the filter, "Snap to" and the AM detector of each mode to stay. The receiver keeps the state of the removed one of each kind in the session, as `demodulatorDefaults`, and a module takes from it what `StateUse::NewModule` allows.
  *Tests:* in `test_engine`, which one a new demodulator follows, a restart without any, a bookmark that adds a radio, and damaged settings. In `test_modules`, what a radio and a decoder take over, and what they don't.
  *Done:* all C++ tests of the changed code and what depends on it pass, and those of the engine and of the modules' settings also with both sanitizers. Not yet clicked through in the app, as the user had it open.
- [x] **7. Bookmarks hold only what belongs to the signal.** Also at the user's wish. `IModule::SaveBookmarkState()` gives a radio's mode with the settings of that mode, the decoder's grid, or the width of the slice. Applying a bookmark no longer changes how the other modes are set up. In AM, the synchronous detector became the default.
  *Tests:* in `test_modules`, a bookmark of every mode, what it holds, and that applying it changes nothing else; the same for the decoder and the recorder.
  *Done:* the tests of the modules, the engine, the panels, the UI and the app pass.

## Deviations from the plan
| Step | The plan said | Done instead | Why |
|---|---|---|---|
| 2, 4 | Nothing about how the tests run | The Python tests run with a worker for each core, up to 8. `test_recording.py` is a CTest test of its own, `python_recording`, which runs alone | The user asked for the workers. They keep all cores busy, and then the recordings in real time lost samples with the sanitizers |

## Checks for the user
- [ ] The system's own folder dialog, opened with the button: it starts in the right folder while the field has a pattern, and the picked folder shows in the field
