# Offset lock: plan

Design: the canvas page "Offset lock · proposal" and [offset-lock-architecture.md](offset-lock-architecture.md).

**Progress:** all 5 steps done.

## Steps
- [x] **1. Two icons on one key, and the padlocks, in imgui-bevel.**
  - `KeySpec::iconOn`, which `KeyGroup` draws while the key is latched on, also greyed out.
  - `icons::DrawPadlock` and `icons::DrawPadlockOpen`, which share their code with the small padlock of a locked dial.
  - The library's README and CLAUDE.md.

  *Tests:* a new `KeyGroupTest`:
  - a key with an `iconOn` draws it only while it is on, also greyed out;
  - a key without one draws the same icon in both states.

  *Done:* all tests pass, without warnings. `KeyGroupTest` also checks that a key that is only held down keeps its first icon, and that the shackle of the open padlock is higher and lacks its right side. The padlocks are looked at in step 3, where the first key shows them. The small padlock of a locked dial is drawn as before. One test, `BasebandRecorderNamesItsRecordings`, fails now and then, in 5 of 16 runs: it presses REC again before the recorder has let go of its last input. It is the same on `main`, as this branch changes nothing that `test_modules` is built from, and was left as it is.
- [x] **2. The offset lock in the engine, and in the session.**
  - `Receiver::SetOffsetLock()` and `HasOffsetLock()`. `TuneSdr()` moves everything that is tuned by as much as the SDR really moved.
  - `SavedReceiver::offsetLock`.
  - `architecture.md` and `interfaces.md`: the rules for tuning, and what the session stores.

  *Tests:* in the engine's tests:
  - 100 to 105 MHz takes a radio from 102.8 to 107.8 MHz, and a second radio and the slice by 5 MHz too; with the lock off, everything is as before;
  - a radio's dial and bookmark, inside the span and past its edge, and a Baseband bookmark;
  - the end of the SDR's range, a locked SDR, and a converter that mirrors;
  - the slice keeps its distance while the recorder is in Full mode;
  - another SDR, and a file and back: the radios stay, and so does the lock's state;
  - a thousand retunes back and forth end at exactly the frequencies where they began;
  - the session keeps the state, is off without it, and moves nothing when it is restored.

  *Done:* all of these tests pass, and nothing had to change apart from `TuneSdr()`. The tests also check that the span rule finds nothing to correct after a shift, and that an unused slice waits at its distance. All earlier tests pass, except the one from step 1 that fails now and then.
- [x] **3. The key in the top bar.**
  - `ui::OffsetLockKey`, right of the second dial, with both tooltips.
  - The `gui-test` skill gets the new layout, and `tests/long_run` an action that presses the key. The long run isn't started.

  *Tests:* a new `OffsetLockKeyTest`:
  - a click toggles the receiver's lock;
  - with a file it can't be clicked, keeps its state and says why;
  - it can be pressed while Baseband records.

  Then, with `gui-test` and `design-sync` at 1x, the top bar is compared with LOCK1 and LOCK4.

  *Done:* all tests pass. In the app at 1x, the key was looked at off, on, under the mouse, with a file and while Baseband records, next to LOCK1 and LOCK4. Both padlocks are within a pixel of the plates; their shackle got more segments, as its top was pointed. The key is 2 px further left than on LOCK1, because the dial before it is that much narrower: the plates space out the letters of its label, and the app never did. The session keeps the state. The new action of the long run was tried by itself, with the HackRF, also while Baseband records.
- [x] **4. A right drag on the grid of the selected module.**
  - `ui::SpanGrid`, and `SpectrumNavigation` with the 6 px before the first step. `OffsetLockKey` makes the grid.
  - `architecture.md`: the drag with the right button.

  *Tests:* in `SpectrumNavigationTest`:
  - `SpanGrid::Nearest()` with the numbers of LOCK3, off the grid, at both ends of the range, and with no step inside it;
  - 5 px move nothing and 7 px do, and back at the start, the first frequency is back;
  - without a grid, a drag begins with the first pixel, and the tests that are there now pass unchanged.

  Then, with `gui-test` and the real HackRF: a drag that takes a radio from the FM station on 94.6 MHz to the one on 95.7 MHz in steps of 100 kHz, with both examples of the request.

  *Done:* all tests pass, the earlier ones unchanged, except the one from step 1 that fails now and then. In the app with the HackRF, both examples of the request came out exactly: from 100 to 105 MHz the radio went from 102.8 to 107.8, and from 100.625 MHz a drag of 5 px did nothing, one of 8 px gave 100.725 and 102.9, and going back restored both. The HackRF had no antenna, so the drag between the stations was repeated with the Airspy, which had one: eleven steps from 94.6 to 95.7 MHz and back. In the waterfall every station stays at its frequency, the RDS of 94.6 MHz is there before the drag and again after coming back, and the audio has no silence during it. 95.7 MHz gave no RDS, but neither did it when tuned directly: it has a neighbour of the same strength on 95.6.
- [x] **5. Review** of the whole branch by the `reviewer` agent.

  *Done:* it found no mistake in how the lock moves the frequencies, and the tests caught all 15 mistakes that it put into the code on purpose. It found three things, all fixed:
  - In a window narrower than about 950 px, the key lay under the bookmark keys and took their clicks. Now what doesn't fit on the left of the top bar is cut off, and can't be clicked there. Checked in the app at 930 and 860 px, and at 1440 px, where nothing changed.
  - The documents and a test said that the radios are back at their stations after a file. A file that doesn't reach that far takes them into its span, and they stay there when the SDR is back, as before this feature. The documents say so now, and a new test opens a real file. The behaviour is as it was: whether the lock should bring them back is a question for the user.
  - A line of more than 120 columns.

  All tests pass afterwards, except the one from step 1 that fails now and then.

## Deviations from the plan
| Step | The plan said | Done instead | Why |
|---|---|---|---|
| 4 | A drag between the stations with the HackRF | With the Airspy | The HackRF had no antenna |
| 4 | `MainView` makes the grid | `OffsetLockKey::DragGrid()` does, and `MainView` passes it on | `MainView` can't be tested without a GPU, so the rule when there is a grid would have had no test |

## Checks for the user
- [ ] How the drag with a grid feels, on your own display and with your own mouse: the 6 px before it starts, and the jumps of 100 kHz when zoomed in.
- [ ] Whether the audio during such a drag sounds as you expect.
