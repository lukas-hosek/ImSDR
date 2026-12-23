# SatDump recordings and other files without metadata: plan

Design: the canvas page "SatDump recordings · planned" and [satdump-baseband-reader-architecture.md](satdump-baseband-reader-architecture.md).

**Progress:** all 6 steps done. Next is the handover.

## Steps
- [x] **1. The reader.** `SigMfReader` becomes `BasebandReader`, which also opens raw files and finds the state of a file: metadata, file name or guess. With it come `ParseSatDumpName()`, the parser of dates in a file of its own, and `SigMfError`, which tells damaged metadata from metadata that ImSDR can't play. The player already opens SatDump's files after this step, still with the old texts.
  *Tests:* `test_io`: names of SatDump with and without milliseconds, with text around them, cut off, with numbers that are zero, too large or overflow, and with impossible dates. Every row of the architecture file's table of files, metadata beside a raw file, complete and not, and the text of every reason for refusing one. pytest with `imsdr_dsp_tool`: a file with SatDump's name gives the same samples as the same data in SigMF, in all four formats and with both spellings of the extension.
  *Done:* all of these tests pass, and so do all others. Two reasons for refusing a file were added to the architecture file: a name without an extension, and a file that can't be opened itself. A rate below 1 S/s counts as missing, not only one of zero.
- [x] **2. The player.** One set of edited values in place of the three corrections, and only one `Metadata()`, with the state Edited after an edit. The warning "Values are guesses" in the header, the texts of the states in the popover, the list of just four formats, and what is wrong with a metadata file in the status bar.
  *Tests:* `PlayerSourceTest`: rate, centre and time of the blocks of a raw file, an edit while it plays and while it is stopped, opening the file again, and the lock. `PlayerPanelTest`: the warning in the state Guess only, how it goes with the first edit, the texts of the four states, and the list. `SessionTest`: an edited file comes back edited.
  *Done:* all tests pass. In the app, the recording from `test-recordings/` under another name began with the warning, and 6 MS/s and 1701.3 MHz, typed while it played, gave the same picture as the right name. Settings without edited values, such as a session's, read the file again. Without a file, the popover says "No file" and the list is empty. The segments of a file that begin behind its end are no longer dropped, as an edit of the format and back would have lost them.
- [x] **3. Refused files.** `ISourceProvider::CheckFile()`, `Receiver::OpenFile()` that checks before it touches the source and returns the reason, and the dialog, for the file dialog and the command line. The file dialog lists all files that can be opened, as "Baseband recordings".
  *Tests:* `ReceiverTest`: after a refused file, the source still runs, a recording goes on, and the file from before is still open. A new `OpenRefusedDialogTest`: the name and the reason, only OK closes it, and the next refused file opens it again. `StatusBarTest`: the errors that the status bar shows stay as they are.
  *Done:* all tests pass. In the app, a file refused on the command line left the last session's file as it was, with its edits, and one refused while a recording played left it playing. The file dialog gets all ten extensions. The long run got two actions, a refused file and an edited rate, and a raw file to play; it wasn't started.
- [x] **4. Long names.** In imgui-bevel, `Paragraph` breaks a word that is longer than the line after its last underscore that fits.
  *Tests:* the lines of SatDump's name at the width of the sidebar and at its narrowest, a long word without an underscore, and that text which fits looks as before.
  *Done:* all tests pass. In the app, SatDump's name has the two lines of the plate at the usual width of the sidebar and at its narrowest.
- [x] **5. The whole app.** With the recording in `test-recordings/`, and with links to it under other names.
  *Tests:* with the `gui-test` skill at 1x scale, against the plates `PlayerRawFiles` and `OpenRefused`: a file in each state, an edit of all three values while it plays, and a refused file while another one plays. A radio tuned below 0 Hz in a file at 0 MHz. pytest with `imsdr_record_tool`: a copy of a raw file in its native format has the same bytes, with the right metadata. All tests, also with both sanitizers.
  *Done:* the app matches the two plates in every state, also with a narrow sidebar, and `--vulkan-validation` is silent. The plates need two corrections at the wrap-up: the app's dialogs have 3 px less padding than `OpenRefused`, and `PlayerRawFiles` has old labels for Decimate. A radio below 0 Hz works. All tests pass in the normal build and with ThreadSanitizer. With AddressSanitizer all pass but one, `test_slice_holds_the_same_signals` at 10 MS/s: slicing takes three times as long as the samples there, so the recorder loses some. `main` does the same. `ParseSatDumpName()` no longer uses `std::regex`, which gave false warnings with AddressSanitizer.
- [x] **6. Review** of the whole branch by the `reviewer` agent.
  *Done:* it found five points, all of them right and all fixed:
  - A bug: editing any value raised a file's rate to 1 kS/s if it was lower, as the three values are now edited together. The player takes every rate that the reader takes, from 1 S/s, and only typing begins at 1 kS/s.
  - A small bug: with a very long file name, "can't be opened" was cut off in the status bar and the player's window. The name is cut off instead, after 80 bytes.
  - Step 3 names a test of the errors in the status bar that wasn't written. `StatusBarShowsErrorsInPlaceOfTheDevice` is that test. For it, the status bar logs its text.
  - `interfaces.md` didn't say that settings without edited values read the file again.
  - One line of a test was longer than 120 columns.

  All tests pass again in the normal build, and those of the changed libraries with both sanitizers. The reviewer couldn't read the canvas and didn't start the app, so those checks are only the ones of step 5.

Each step also brings `architecture.md`, `interfaces.md` and the `gui-test` skill up to date with what it changes.

## Deviations from the plan
| Step | The plan said | Done instead | Why |
|---|---|---|---|

## Checks for the user
- [ ] The system's file dialog shows the raw files under "Baseband recordings"
- [ ] Recordings of SatDump in `.cs16` and `.cf32`, as only one in `.cs8` is here
