# RTL-SDR: plan

Design: the canvas page "RTL-SDR · proposal" and [rtlsdr-architecture.md](rtlsdr-architecture.md). The measurements: [rtl-sdr-investigation.md](rtl-sdr-investigation.md).

**Progress:** all 7 steps done, the last one asked for after the handover. Next: the user tries it, then the wrap-up.

## Steps
- [x] **1. The settings and the loss meter,** which need no device.
  - `RtlSdrSettings`: the eight rates, the 29 gains, the two filters, PPM, the limits, what a baseband recording locks, and JSON.
  - `RtlSdrLossMeter`: gets the time and the sample count of each transfer, and tells how many samples were lost.
  - The library `imsdr_rtlsdr`, still without librtlsdr.

  *Tests:*
  - settings: the defaults, values outside the limits, a rate and a gain that don't exist become the nearest one, saving and loading, and a Bias-T that is never loaded;
  - loss meter, with simulated arrivals at all eight rates: jitter, a clock that is 100 ppm off either way for an hour, and stalls that the transfers cover give no loss. Losses from 1.5 ms to 2 s are right to within 0.1 ms, also two in a row.

  *Done:* all tests pass, without warnings. At each rate, the loss meter gave no false alarm in a simulated hour, with a clock 100 ppm off either way. It found every loss, with an error of at most 0.2 ms. That is more than the 0.1 ms above, because the simulated delays on the way are about 0.1 ms, much more than the stick's, and because a clock that is 100 ppm off drifts by 0.1 ms until a loss is certain. So the test allows 0.25 ms. Saving and loading and the lock are tested in step 2, as the source does them.
- [x] **2. Receiving above 26.5 MHz.** The range begins there until step 4.
  - `IRtlSdrLibrary` and `RtlSdrLibrary`: the list of sticks with "#2" for equal serial numbers, the tuners that are refused, the V4, the harmless call that goes first, and the USB thread.
  - `RtlSdrSession` and `RtlSdrSource`: the order of the calls, the first 4 transfers thrown away, the loss meter, and the Bias-T switched off at the end of every run.
  - Shared code: the hardware text from a virtual method, a device that isn't opened when it is plugged in, and the picker's label for "#2". The HackRF and the Airspy behave as before.
  - `imsdr_rtlsdr_tool <seconds>`, with options for rate, decimation, retunes per second, frequency, gain and filter. It never switches on the Bias-T.
  - README: `librtlsdr-dev` in the `apt install` command and in the table. architecture.md: the RTL-SDR, its rates, filter, threads and lost samples. interfaces.md: `IRtlSdrLibrary` and the changes of the shared code.

  *Tests,* in `RtlSdrSourceTest` with `FakeRtlSdr`:
  - the calls at the start and for each setting; a new gain, filter or PPM begins no new run, a new rate or decimation does;
  - a call that fails at the start or later ends the run with its error;
  - the Bias-T: a new source begins with it off, it is switched off after every kind of end except unplugging, comes back with the next run while its key is on, as with the Airspy, and is never saved;
  - two sticks with the same serial number: names, labels and separate settings;
  - a V4 is accepted, an E4000 and another R828D are refused with the message;
  - lost samples: a gap of the right length, Dropped counts one, and nothing counts after the run was told to end;
  - plugging in opens nothing, unplugging ends the run;
  - the lock; and the USB thread doesn't allocate.

  Then, with the real stick and the tool: each rate for 20 s without losses, also with 16× decimation. The process stopped for 1 s in the middle: the gap has the right length. Both filters. The speech and RDS of a real station are checked in step 5, with the app.

  *Done:* all tests pass, without warnings, and those of the RTL-SDR with both sanitizers too. With the real stick on 95.7 MHz, all eight rates ran for 20 s each without a lost sample, partly while the PC was compiling and running the tests. So did 2.4 and 3.2 MS/s with 16× decimation, and the 2.1 MHz filter. With the process stopped for 1 s at 2.4 MS/s, 565 ms were reported as lost: the transfers hold the other 437 ms. What arrived and the gap together were as long as the run, 6.0 s. The first samples come 1.3 s after the start.
- [x] **3. Blocks with the right frequency while tuning.**
  - `SdrSession`: a tuning has a time from which it holds. It is the end of the call, unless the kind of device says otherwise.
  - `RtlSdrSession`: 0.7 times the length of the last such call after its start.
  - architecture.md and interfaces.md: when a new frequency holds, in place of "after the call".

  *Tests:*
  - a fake stick whose samples change 60 ms into a call of 95 ms: blocks before and after have the right frequency, to within one transfer, also at ten retunes per second;
  - the first tuning of a run holds at once;
  - the tests of the HackRF's and the Airspy's sources pass unchanged.

  Then, with the real stick: 88.2 and 95.7 MHz in turn, ten times a second. The spectrum of each block tells which one it was received at. At most one block per change may be marked wrong.

  *Done:* all tests pass, without warnings, and those of the RTL-SDR with both sanitizers too. Without the change, the new test fails. With the real stick, 60 changes each at 0.96 and 2.4 MS/s (ten a second) and at 3.2 MS/s (five and two a second): no change was marked more than one block off, and 31 to 52 of the 60 were exact. At first, some were off by three blocks, as the harmless call after a pause takes 8 to 9 ms. So it now comes before the time is measured.
- [x] **4. HF.** The range now begins at 0.5 MHz.
  - Direct sampling with the digital AGC below 26.5 MHz, except on the V4. After the way back, gain and filter are set again.
  - `SdrSource::Tune()` begins a new run where the kind of device needs one, with the end `Restarting`.
  - First, measure when a new frequency arrives on HF, and use that for the time from step 3.
  - architecture.md: HF. interfaces.md: what `Restarting` means. The investigation: the new measurement, and its column on ImSDR says what is done.

  *Tests,* in `RtlSdrSourceTest`:
  - crossing 26.5 MHz both ways: one new run each, the calls in the right order, gain and filter back;
  - crossing while the source is starting, while it restarts, and several times in quick succession: it ends on the last frequency;
  - tuning on one side of it begins no new run;
  - through a converter, the tuner's frequency counts, not the one shown;
  - a V4 crosses without a new run and without direct sampling;
  - while locked, nothing changes;
  - a radio's recording goes on across 26.5 MHz, in one file.

  Then, with the real stick and the tool: crossing 20 times without an error, and nothing lost on HF at 2.4 and 3.2 MS/s. A strong FM station has the same level before and after a visit to HF.

  *Done:* all tests pass, without warnings, and those of the RTL-SDR with both sanitizers too. With the real stick, 20 crossings gave 20 new runs, no error and no loss. It took 0.27 s down and 0.74 s up until samples came, a little longer than planned, as the start of a run is in it. 95.7 MHz had −20.0 dBFS each time, to within 0.1 dB. Stations on 909 and 1188 kHz were at their places. 20 s at 1.2 MHz lost nothing at 2.4 and 3.2 MS/s. On HF, tuning takes 27 ms and the new frequency arrives after 8, so it has a factor of its own (0.3). None of 240 changes there was marked more than one block off.
- [x] **5. The window, the popover and the app.**
  - `RtlSdrPanel` in `imsdr_rtlsdr_panel`: the rows and lines of plates RT1 and RT2. `CorrectionKeys` can leave out the IQ balancer, and `SdrDeviceRows` gets the whole text of its last row.
  - `RegisterRtlSdr` in `App.cpp`, after the Airspy.
  - README: the sources, and the hint about `plugdev`. The `gui-test` skill: the source picker and the window. `tests/long_run/controls.py`: the player is one row lower.

  *Tests,* in `RtlSdrPanelTest` with `ImGuiTester`:
  - each control changes its setting, and the rate slider stops at all eight rates;
  - on HF: Gain reads "auto" and is greyed out with Filter, and the right line shows on each side of 14.4 MHz. With a V4, none of it;
  - while locked: Rate, Decimate, Filter and PPM are greyed out;
  - the narrowest sidebar, the folded text, the popover and Reset;
  - the panels of the HackRF, the Airspy and the player look as before.

  Then, with `gui-test`: the app against plates RT1 to RT3. With the real stick: a stereo station with RDS on 95.7 MHz, tuning over 26.5 MHz and back, a baseband recording of the full span that is played afterwards, and the settings after a restart of the app.

  *Done:* 11 new tests; all others pass unchanged, also those of the other panels. In the app at 1440 × 900, the window, the popover, the source picker, the folded text, the locked state, both HF lines and the narrowest sidebar look like the plates, apart from the row below in the table. With the real stick:
  - 95.7 MHz came in with its station name and song from RDS. Tuning to 1.2 and 20 MHz and back left a gap in the waterfall, and the stations were in place again.
  - 23 s of the full span were recorded while the window was locked, as cu8, and played afterwards with every station in its place.
  - After a restart, gain, rate, filter and DC block were as before, and the Bias-T was off.
  - Dropped stayed at 0 throughout.
- [x] **6. Review** of the whole branch by the `reviewer` agent. After its fixes, all tests once more, also with both sanitizers, and each rate with the real stick.

  *Done:* it found three bugs and gaps in the tests and documents. All are fixed, and each fix of a bug has a test that fails without it:
  - **The Bias-T could come on at another stick** with the same serial number, when the first one was unplugged or swapped with the switch on. The switch now goes off once a stick was plugged in or unplugged, as soon as nothing is received. That also covers a swap while stopped, which the review didn't mention. The HackRF and the Airspy have serial numbers of their own and keep their switch as before.
  - **Two sticks that the user may not open** were listed as one device without a name.
  - **If the kernel's driver kept the stick,** the error blamed the tuner, as librtlsdr reports success then.
  - **Tests:** the harmless call after a pause and the tuning time on HF weren't covered. The new `RtlSdrLibraryTest` runs `RtlSdrLibrary` with a stand-in for librtlsdr.
  - **Shared code:** the Rate row is now `SampleRateSlider`, also for the HackRF, and `SdrSession` switches off the Bias-T after a run, also for the Airspy.
  - **Documents:** interfaces.md on runs, the lock and `Restarting`, two missing rows in the table below, and five lines that were too long.

  Rejected: a better message than "has stopped sending samples" when one of two equal sticks is unplugged. Nothing tells ImSDR which of them is gone.

  Not covered: ImSDR looks for sticks once a second. If one of two equal sticks is unplugged and Play is pressed within that second, the other one can still get the voltage.

  Afterwards, all tests pass, those in C++ also with both sanitizers. With the real stick, each rate ran for 5 s without a loss, also with 16× decimation, the narrower filter, on HF and while tuning four times a second. A stall of 1 s was found with its full length.

- [x] **7. The rate 1.8 MS/s, and the 6 MHz filter,** as the user asked.
  - The user first wanted all available rates. All whole ones that divide the chip's clock evenly and those of SDR++ and SoapyRTLSDR were tried, 16 altogether. From these, the user chose the eight of before and 1.8.
  - A third key for the filter, for tests.

  *Tests:* those of the settings, the loss meter, the source and the panel, with the new values. All rates divide the clock evenly.

  *Done:* all 12 C++ test programs and 545 Python tests pass (1 skipped). With the real stick, 1.8 MS/s ran for 12 s without a loss. In the app, the filter could be changed to 6 MHz and back while it received. The trial showed that 2.56 MS/s repeats every signal three times, 30 to 39 dB weaker, and that none of the other 15 rates does ([False copies](rtl-sdr-investigation.md#false-copies)).

`docs/features.md` and its screenshot follow in the wrap-up. The investigation stays, for the V4 and other sticks.

In all steps, the Bias-T of the real stick stays off, and nothing is written to its EEPROM. The builds and test data are in `/dev/shm`.

## Deviations from the plan
| Step | The plan said | Done instead | Why |
|---|---|---|---|
| 1 | Losses are found to within 0.1 ms | The test allows 0.25 ms for each | The simulated delays are 0.1 ms, and a clock that is 100 ppm off adds as much until the loss is certain |
| 2 | A harmless `rtlsdr_set_testmode(dev, 0)` before each group of calls | `rtlsdr_set_agc_mode()` with the value it has, and only after a pause of 0.15 s | The test mode shares a register with the digital AGC, so it would switch the AGC off on HF |
| 2 | Every run sets everything, as with the other SDRs | Only the first run after opening. The next ones set what has changed | Setting everything takes about 0.4 s, so changing the decimation would interrupt the picture for that long |
| 2 | Test that nothing counts after the run was told to end, with the fake | `RtlSdrLibraryTest` does it, since the review | Only `RtlSdrDevice` drops those transfers, so the session never learns of them |
| 2 | Test that two sticks with the same serial number have separate settings | Only that their ids differ | `ReceiverKeepsTheSettingsOfEveryDevice` tests that settings are kept by id |
| 3 | `SdrSession` asks the kind of device for the time | The device's session tells it, with `ExpectTuning()`, right before it tunes | Only it knows when the harmless call is over |
| 5 | The Gain row of plate RT1 is 24 px high | 22 px, like every other row | 24 is the height of the Airspy's rows with an Auto key, copied by mistake. The plate gets corrected in the wrap-up |
| 5 | Eight rates and two filters, as on plate RT1 | Nine rates and three filters, in step 7 | The user asked for them. The plate follows in the wrap-up |

## Checks for the user
- [ ] The Bias-T, with something on the antenna port that needs it. It has to be off again after Stop and after quitting.
- [ ] Unplug the stick and plug it in again, while it receives and while it records.
- [ ] The feel of a drag with the right button: the stick can be tuned only about ten times a second.
- [ ] HF with an antenna made for it: stations below 14.4 MHz, and how much the mirrored ones disturb up to 26.5 MHz.
- [ ] Weak signals just above 26.5 MHz, such as CB radio at 27 MHz. The measurements found only noise there.
- [ ] A USB hub or a slower PC, if you use one: Dropped stays at 0.
