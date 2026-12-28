# Spur suppression for the Airspy R2: plan

Design: the canvas page "Airspy spur suppression · planned" and [airspy-spur-suppression-architecture.md](airspy-spur-suppression-architecture.md).

**Progress:** 4 of 6 steps done. Step 5 waits for the user's yes, so step 6 is next.

## Steps
- [x] **1. `dsp::PatternSuppressor`.** It learns and subtracts the pattern, begins afresh after a loss that nobody reported, and moves on after one that was. With what it needs in `base/Simd.hpp`. `suppressor.py` moves from the prototypes to `tests/reference/`. Nothing uses the class yet.
  *Tests:* against the reference, through `imsdr_dsp_tool`: at most one unit of ci16 apart, with the same restarts. `test_dsp`: a known pattern disappears and the noise stays; blocks of any length give the same samples; losses, reported or not; carriers beside a notch; samples near full scale don't wrap around; no allocation. `test_base` for the SIMD functions. A line in `imsdr_benchmark`: at most 0.5 % of a core at 12 MS/s.
  *Done:* all tests pass. The C++ code differs from the reference by at most one unit, in 5 of a million numbers, with the same restarts. That holds for five of the real recordings too, one of them with forced losses. It takes 0.15 % of a core at 10 MS/s on a Ryzen 9 9950X3D, where the conversion to IQ takes 1.0 %. The table's dither leaves lines of −127 dBFS on average.
- [x] **2. The Airspy uses it.** `AirspySettings::suppressesSpurs`, on by default, `CanSuppressAirspySpurs()`, the call in `AirspySession`, and "spurs suppressed" in the description of recordings. `imsdr_airspy_tool` gets an argument that switches it off. The fake Airspy can add a pattern, and lose samples without a word.
  *Tests:* `AirspySourceTest`: the DSP stream and the raw blocks are clean at 12, 10 and 6 MS/s, with and without decimation; every run learns afresh; a reported loss, a missing block and a silent loss; switching it off and on while receiving, also while the source is locked; nothing is changed at 2.5 MS/s or when it is off; the setting survives saving; no allocation. The existing tests that compare exact samples switch it off.
  *Done:* all tests pass, and those of the Airspy, `dsp` and `base` with ThreadSanitizer and AddressSanitizer too. The new ones notice each of four faults that were built in on purpose: a reported loss or a missing block that doesn't move the pattern, and a run or a switch that doesn't begin afresh.
- [x] **3. The checkbox.** The row Spurs in the cog's popover, as on the plate `PopAirspySpurs`.
  *Tests:* `AirspyPanelTest`: the click, greyed out at 2.5 MS/s with its state kept, usable while Baseband records, and Reset. The app against the plate with the `gui-test` skill, whose SKILL.md gets the new row.
  *Done:* all tests pass. In the app, the popover looks like the plate, also at 2.5 MS/s and while Baseband records, and Vulkan's validation is silent. With the real Airspy at 12 MS/s, the lines go and come with the box, and nothing else in the spectrum changes. `tests/long_run` needs no action for it, as it doesn't use the Airspy.
- [x] **4. With the device,** with the terminator on, without the Bias-T, and one program at a time.
  *Tests:* `imsdr_airspy_tool` at every rate: no lost samples, and the strongest line with and without the suppression, against the table in the architecture file. At 12 MS/s with several starts, so that both states of the clock are seen. Losses forced by stopping the program: the lines are gone again within about 10 ms. The app: a full-span recording that is clean when it is played, and one made while the box is switched. The CPU load with and without it. `airspy-investigation.md` gets what is new about the lines, their origin, the two states, USB and the wobble of the clock.
  *Done:* no samples were lost at any rate, in 39 runs of 1 to 7 s. The strongest lines, in dBFS of the converter as in the architecture file, over 7 pairs of starts at 12 MS/s and 9 at 6: 12 MS/s in state A −66 → −98 to −100, in B −61 → −91; 10 MS/s −86 → −101 to −102; 6 MS/s in the noisy state −63 → −85, in the quiet one −65 → −92. So they are as low as the table says, within 1 dB. With 12 forced losses at 12 MS/s, the lines were back for 8.2 ms at most, and in 3 of them not at all. A recording of the full span, during which the box was off for 2.2 s, shows the lines only there when it is played. The CPU time at 12 MS/s was 5.2 % of a core with the suppression and 5.4 % without, so the difference is within the spread. The forced losses also showed an older fault that has nothing to do with this feature: what libairspy reports as lost isn't counted as Dropped. It was suggested to the user as a task of its own.
- [ ] **5. The released firmware, only once the user says yes to flashing.** By the rules of the firmware project: the present firmware is read back and kept first, each image is compared after writing, and the present one is flashed again at the end. If there is no answer yet, step 6 comes first.
  *Tests:* the strongest line at 12, 10 and 6 MS/s, and `imsdr_airspy_tool` with many retunes per second: how often the pattern is learned afresh, and how long the lines are seen.
- [ ] **6. Review** of the whole branch by the `reviewer` agent.

## Deviations from the plan
| Step | The plan said | Done instead | Why |
|---|---|---|---|
| 1 | The results are checked in `test_dsp` | In `tests/test_pattern_suppressor.py`, with the code run by `imsdr_dsp_tool`. `test_dsp` checks that nothing is allocated, and that a new run begins as if new | All other DSP routines are tested like that, and numpy measures spectra more easily |

## Checks for the user
- [ ] With an antenna at 12 MS/s: whether the lines are gone beside real stations too, and whether anything looks or sounds worse than with the box off
- [ ] Dragging the dial at 12 MS/s: whether the lines flicker
