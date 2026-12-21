# AGC in the radio's settings: plan

Design: the canvas page "AGC in the radio's settings · proposal" and [agc-architecture.md](agc-architecture.md).

**Progress:** all 5 steps done. What is left are the checks for the user, and the wrap-up.

## Steps
- [x] **1. Hang, decay, highest gain and fixed gain in `dsp::AutomaticGain`.**
  - The reference in `tests/reference/radio.py` comes first, with the hang rule of the architecture file. Then the C++ and `imsdr_dsp_tool automatic_gain`, with the new arguments and a switch of the settings in the middle of the signal.
  - `SetRecovery` becomes `SetDecay`, and `kMaxAutomaticGain` goes away.
  - Until step 2, `RadioChain` maps the speed keys to the new calls: Slow and Fast as before with no hang, and Off as a fixed gain of 40 dB.
  - `architecture.md`'s section on the automatic gain describes the new behaviour.

  *Tests:* `test_radio.py` compares the C++ with the reference: the presets of all modes, a low highest gain, the fixed gain, automatic to fixed and back, and a reset. It also checks:
  - the hang and then the decay after a step down;
  - that a slightly weaker signal gets its own gain after the hang;
  - that noise rises to the highest gain and no further;
  - that a fixed gain multiplies exactly.

  The radio's earlier tests pass, its allocation test included.

  *Done:* the C++ is equal to the reference within 1e-4 of the largest sample in 22 cases: the presets of all three modes, a highest gain of 20 dB, a fixed gain, a switch from automatic to fixed and back, and a highest gain lowered while it runs, each with and without a reset. After a step down by 40 dB, the gain stays for the hang and is e times higher one time constant later, within 5 %. Noise rises exactly to a highest gain of 20 or 100 dB. A fixed gain multiplies within 1e-4. All 156 tests of `test_radio.py`, `test_dsp` and the radio's tests in `test_modules` pass, and the build has no warnings.
  *Found:* the rule decided for the hang, B, kept a steady signal up to 6 dB below its gain after a stronger one, until a pause. The user chose the classic rule A instead.
- [x] **2. Each mode's AGC settings, in the chain and in files.**
  - `AgcSettings` in `AmSettings`, `SsbSettings` and `CwSettings`, with the defaults from the table of presets, and `agc` gone from `ModeSettings`.
  - `kAgcHangs`, `kAgcDecays`, `CurrentAgc`, `AgcSpeedOf` and `SetAgcSpeed`, and the limits in `LimitRadioSettings`.
  - JSON in `RadioSettingsJson.hpp`.
  - `RadioChain::Apply()` sets everything.
  - The window's AGC row stays until step 3, now through `AgcSpeedOf` and `SetAgcSpeed`.
  - `interfaces.md`, and the table and the radio's settings in `architecture.md`.

  *Tests:* in `RadioTest`:
  - every mode's AGC through JSON and back;
  - a bookmark carries it, and leaves the label and volume;
  - a file with the old `common.agc` loads with the defaults;
  - the limits;
  - `AgcSpeedOf` and `SetAgcSpeed` in each mode;
  - Reset;
  - a fixed gain of 20 dB is 20 dB louder than one of 0 dB;
  - the allocation test also changes the new settings while it receives.

  The chain tests in `test_radio.py` use the new JSON.

  *Done:* all of the above pass. The chain is equal to the reference with the AGC off at 35 dB, with CW slow, and with AM's highest gain at 30 dB and a decay of 0.05 s, besides every mode's defaults. A fixed gain of 20 dB is 20.00 dB louder than one of 0 dB. The whole suite passes with the new defaults, SSB's hang and CW's Fast included, and the build has no warnings.
- [x] **3. The AGC section in the popover.**
  - `DrawAutomaticGain()` leaves the window. `DrawAutomaticGainSettings()` comes after the mode's section, in AM, USB, LSB and CW, with the texts and tooltips of the plates.
  - The long run's harness is kept up to date with the layout: an AGC action in the popover, and the popover's lower rows computed from each radio's mode and AGC. It isn't run.
  - The `gui-test` skill gets the new layout.

  *Tests:* in `RadioPanelTest`:
  - the window has four rows in every mode;
  - the section is there only in AM, USB, LSB and CW, with Hang only in USB, LSB and CW;
  - the keys set the presets, and a slider moved by hand turns the lit key off;
  - Off shows Gain;
  - Reset brings back the defaults.

  Then, with `gui-test` and `design-sync` at 1x, the window and the popover in each mode are compared with plates AGC1 to AGC5, and the positions in the long run's harness are checked against the screenshots.

  *Done:* all of the above pass, with `test_panels`, `test_modules`, `test_ui`, `test_engine` and `test_app`, and no warnings.
  - The app at 1x, 1440 × 900, was compared with the plates:
    - The window has the rows of AGC1, to within 1 px: Filter, Squelch, Volume and Audio at 59, 88, 116 and 144 px below the header.
    - The popover matches AGC2 to AGC5 in AM, USB, CW and USB with the AGC off: every row and key, the (i) and Reset are within 1 px of the plate.
    - CW starts on Fast, with a hang of 100 ms and a decay of 0.1 s. The Off key's tooltip and the mode's tip show.
  - In the long run's harness, the screenshots confirmed:
    - the Speed row at +148 px from the header;
    - the first slider at +177;
    - the rows below moving by 64 px plus 28 px a slider: Folder, "record when open", Label, Snap to and Reset.

    The range of the popover's sliders was 9 px too wide and is corrected.
- [x] **4. The whole test suite, and the documents.**
  - `cmake --workflow --preset default` passes, with no warnings.
  - The `README.md` and `.claude/CLAUDE.md` mention the AGC only in general terms, and are checked for that.
  - No long run. The sanitizer presets only if the user allows them, as the system disk is failing.

  *Tests:* everything.

  *Done:* the whole suite passes in the optimised build and with the thread sanitizer, before and after the review's fixes. With the address sanitizer, everything passes but `test_slice_holds_the_same_signals` at 10 MS/s with a slice of 8 MHz, which fails every time: its recording has more than one capture, so samples were lost. Neither the recorder nor anything else that `imsdr_record_tool` runs was changed here, so it is fixed separately. `main` itself wasn't built with the address sanitizer to compare. The build has no warnings from ImSDR's code, except four from GCC's `<regex>` in `SessionTest.cpp` with the address sanitizer.
- [x] **5. Review** of the whole branch by the `reviewer` agent.
  *Done:* it found no bug in the app. Everything it found was fixed, nothing rejected:
  - The long run clicked in the wrong rows of the sixth radio's settings, as that popover moves up to fit into the window. It now changes the settings only of the first five. In the app, the fifth one's rows are where the harness expects them.
  - A switch from automatic to fixed and back in one run, a hang shortened while it lasts, and a reset in the middle weren't tested. `imsdr_dsp_tool automatic_gain` now takes a list of settings, one for each block, and the three tests are there. Each fails when the line that it is for is removed.
  - The JSON names of `AgcSpeed` were unused, a few lines were too long, and two comments in the tests were wrong or about older files.

## Deviations from the plan
| Step | The plan said | Done instead | Why |
|---|---|---|---|
| 3 | The long run keeps each radio's mode and AGC from its own clicks | Its popover actions below the AGC first click a mode key and a Speed key | The app saves its session only when it quits, and bookmarks change the mode, so clicks alone would lose track |
| 5 | The long run changes the settings of any radio | Only of the first five | The sixth one's popover moves by its height, which the harness can't know before its first click |
| 1 | A piece within 6 dB of the held level restarts the hang (rule B) | Only a piece at least as strong as the level does (rule A) | With B, a steady signal after a stronger one stayed up to 6 dB too low. The user chose A |

## Checks for the user
- [ ] SSB on a real signal, Slow and Fast: the noise stays down between words, and nothing pumps
- [ ] CW on a real signal: the noise stays down between characters
- [ ] AM broadcasting on a fading signal, Slow and Fast
- [ ] Off: whether 40 dB is a sensible default gain
- [ ] Whether the stops of Hang and Decay are the right ones
