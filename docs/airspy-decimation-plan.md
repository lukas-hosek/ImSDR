# Narrower filter for the Airspy R2 with decimation: plan

Design: [airspy-decimation-architecture.md](airspy-decimation-architecture.md). There is no page on the canvas, as no control is added.

**Progress:** 6 of 6 steps done.

## Steps
- [x] **1. The lowest frequency.** The Airspy's range begins at 26.7 MHz at every rate, instead of 24. This also fixes that the tuner doesn't lock at 2.5 MS/s below 25.5 MHz.
  *Tests:* `AirspySourceTest`: the range with and without decimation, and tuning below it.
  *Done:* the range is the same at all 20 combinations of rate and decimation. All tests pass.
- [x] **2. A carrier for the fake Airspy.** It delivers real samples with a carrier at a given RF, as the real one would for its frequency, rate and clock error. Nothing in the app changes yet, so the test shows that the fake is right before step 4 relies on it.
  *Tests:* the carrier appears in the DSP stream at the right frequency and level at every rate and decimation, with PPM, and through a converter that mirrors.
  *Done:* at all 20 combinations of rate and decimation, the carrier was within 1 Hz of its place, with the right level and nothing else above −70 dB: in the plain case, with a clock error of 100 ppm, and through a converter that mirrors. All tests pass.
- [x] **3. A shift in the front-end.** `SourcePipeline::BeginRun()` and `FrontEndProcessor::PrepareRun()` get the kept centre, and the front-end shifts by it before it decimates. No source uses it yet.
  *Tests:* `FrontEndProcessorTest`: the shift in both directions, mirrored samples, blocks of odd lengths, a retune, and no allocation. `test_front_end.py`: the C++ routines in the order of the chain against the prototype's numpy code. A line in `imsdr_benchmark`.
  *Done:* the C++ chain is within one step of ci16 of the numpy code at 12, 10 and 6 MS/s with 2× to 16×. Carriers in the inner 90% of what is kept keep their level and place, and those outside are 78 dB down or more. The shift takes 0.4% of a core at 20 MS/s. All tests pass.
- [x] **4. The Airspy tuned lower.** `AirspyKeptCenter()`, the frequency that the device gets, the automatic filter and the range of the slider.
  *Tests:* `AirspySourceTest`: the numbers at every rate and decimation, the oscillator's lowest frequency, and the calls at the start, after tuning and with PPM. The carrier of step 2 still appears at the same place. `AirspyPanelTest`: the filter with decimation, automatic and by hand. The tests of the other SDRs, the player and the recorder pass unchanged.
  *Done:* the kept centre, the filter and the slider's range are as designed at all 20 combinations of rate and decimation, and the oscillator never gets below 27.66 MHz. The carrier is still at its place in all 60 cases. Four deliberate mistakes made that test fail: the wrong direction in the front-end or in the session, no regard for a converter that mirrors, and PPM applied to the shift too. All tests pass, and the C++ ones also with ThreadSanitizer and AddressSanitizer.
- [x] **5. With the device.** Without the Bias-T, and one program at a time.
  *Tests:* `imsdr_airspy_tool` at 12, 10 and 6 MS/s with 2× to 16×, and at 2.5 MS/s with 16×: no lost samples. The same stations at the same frequencies as before, and the noise floor against the prototype's. The tuner locks at 26.7 MHz at every rate and decimation. The app with the `gui-test` skill: the Filter row with decimation, automatic and by hand, and a recording of the full span with 4× that the player shows at the right frequency. The results go into `airspy-investigation.md`.
  *Done:* no lost samples in 18 runs of 2 to 5 s: at 12, 10 and 6 MS/s with 1× to 16×, at 2.5 MS/s with 1× and 16×, and at 10 MS/s with 4× while retuning ten times a second. The same strong stations as without decimation, and the carrier of 95.7 MHz at the same place at all 20 combinations, within 110 Hz. The tuner locked at 26.7 MHz at all 20, five times out of five. With 88.2 MHz just above what is kept, the noise floor was 10 dB lower at levels 10 and 11, where the prototype had 1.5 and 9 dB: the station was stronger this time. It overloaded the front stages from level 12 on, where the prototype still gained 9 dB. Elsewhere it was 0.2 to 3 dB lower, as with the prototype.
  In the app at 10 MS/s with 4×, the stations stay at their frequencies, and the radio gets the RDS of 95.7 MHz. Filter shows 3.5 MHz with Auto, and goes down to 2.2 MHz by hand. A recording of the full span has 2.5 MS/s at 95.6 MHz in its file, and the player shows its stations at the right frequencies.
- [x] **6. Review** of the whole branch by the `reviewer` agent.
  *Done:* no bugs, and three minor findings, all fixed and none rejected. On a computer with 96 tests at once, the carrier test failed in about 1 of 10 runs, because the front-end lost a block that the test didn't even look at: it now checks only the samples that it uses. The thread table of architecture.md lacked the shift. And the documents promised too much: a station up to about 0.5 MHz above what is kept still reaches the converter at full strength. The reviewer built nine deliberate mistakes into a copy, and the tests caught all of them. It couldn't use the Airspy, as the app had it, so the results of step 5 were not measured a second time.

## Deviations from the plan
| Step | The plan said | Done instead | Why |
|---|---|---|---|

## Checks for the user
- [ ] With decimation and a strong station below the span that is left, or more than 0.5 MHz above it: whether the higher gain that is possible now helps with weak stations
- [ ] Whether the automatic filter leaves the lower edge of the decimated span as clean as it was
