# Airspy improvements: plan

Design: the canvas page "Airspy rates and filter · proposal" and [airspy-improvements-architecture.md](airspy-improvements-architecture.md).

**Progress:** all 5 steps done. Next is the handover.

## Steps
- [x] **1. Fixes of the conversion, the meter and the default gain.** Committed before the design of the rest, as four commits.
  - The real samples become IQ of half the amplitude, so that clipped signals no longer leave mirror images. Levels read 6 dB lower.
  - The ADC meter ends at −3.6 dBFS, where the signal clips.
  - The default gain is Sensitive 10.
  - The report on the images, and what architecture.md says about the edges of the span.

  *Tests:* the conversion against its numpy reference, also with clipped signals, and the default gain in `AirspySourceTest`. The meter's end has no automatic test and was checked in the app.

  *Done:* the tests of `dsp`, `modules`, `panels`, `engine`, `io`, `base` and `app` and `test_front_end.py` pass, and the build has no warnings. The other tests weren't run. In the app with the real Airspy, new settings start at Sensitive 10, and at level 21 the meter reaches its end in the warning colour.
- [x] **2. The rates 12 and 6 MS/s.**
  - `kAirspySampleRates` gets both. `AirspyLibrary::Open()` sets the sample type, and `SetSampleRate()` doubles the rates that the firmware doesn't list.
  - USB packing is always on, set by `AirspyLibrary::Open()`. The setting, `IAirspyDevice::SetPacking()` and the option of `imsdr_airspy_tool` go away.
  - Firmware older than 1.0.0-rc7 has neither rate. The header of the window then says "firmware too old" in the warning colour, and the error in the status bar names the version that is needed and the one that the Airspy has.
  - In the window, four rate keys with "MS/s" behind them. The popover loses the row USB packing.
  - architecture.md: the rates, how to ask libairspy for them, the device's own lines, the times that depend on the rate, and USB packing. interfaces.md: what `IAirspyDevice` promises, and what is locked. The `gui-test` skill: the keys.

  *Tests:*
  - settings: both rates are kept, and others become the nearest one;
  - source: each rate reaches the device; a refused rate ends the run and shows its error;
  - firmware: which versions have which rates; with an old one in the fake device, the error for 12 and 6 MS/s, and none for 10 and 2.5;
  - panel: the four keys, also in the narrowest sidebar, the popover, and the warning in the header.

  Then, with the real Airspy and `imsdr_airspy_tool`: each rate for 20 s, without losses and at the right speed, and changes between all of them on an open device. With `gui-test`: the window and the popover against plates AR1, AR3 and AR4, and stations in the right place at 12 and 6 MS/s.

  *Done:* all tests pass, and the build has no warnings.
  - The real Airspy, 20 s at each rate: 12,000,317, 9,998,376, 6,000,446 and 2,499,288 samples per second, nothing lost, and the front-end's queue at most 10 % full. After 13 changes between all rates on an open device, the speed was right each time and nothing was lost.
  - In the app, at 12, 10 and 6 MS/s, the stations are in the right place and nothing is dropped. The window and the popover match the plates.
  - Old firmware was only simulated, by a library that is loaded before libairspy and reports 1.0.0-rc6: the header and the status bar say what they should.
  - `SdrSource::NeedsNewRun()` went away too, as nothing but the USB packing used it.
- [x] **3. The tuner's filter in the source.**
  - `AirspySettings::filterWidth`, the table of the 64 steps, Auto, and the functions for the stops, the step and the registers.
  - `IAirspyDevice::SetFilter()`. It is set after every start, and when it changes while the Airspy receives.
  - Locked while Baseband records, and saved per device.
  - An option of `imsdr_airspy_tool` for the width.
  - architecture.md: the filter, its widths and Auto, in place of what it says about the lowest 1 MHz of the span. interfaces.md: the setting, what is locked, and `SetFilter()`.

  *Tests:*
  - settings: the stops of each rate, Auto for every rate and decimation, a width by hand that survives a change of the rate, and saving and loading;
  - registers: five steps against the values that were read from the device;
  - source: the filter comes after the start in every run; a change sends only the filter and begins no new run; a failure at the start and one later both end the run and stop the device; the lock.

  Then, with the real Airspy: the station on 88.2 MHz, 0.2 MHz below the span at 12, 10 and 2.5 MS/s, with Auto and with the widest filter. Its image has to be as weak as it was in the measurements for the design. Again no losses, also while the filter changes several times per second.

  *Done:* all tests pass, and the build has no warnings.
  - The image of 88.2 MHz, received through the app's own source, compared with the station inside the span: −42 dB at 12 MS/s, −46 at 10 and −34 at 2.5. With the widest filter that each rate offers it is −36, −9 and −20 dB. At 10 and 2.5 MS/s, 88.6 MHz, where the image falls, has the same level without the image, so there it is weaker than these numbers.
  - No losses in 12 s at each rate with ten new filters per second, nor in 13 changes between the rates, and the speed was right.
  - `NearestSampleRate()` is now `NearestValue()`, as the widths use it too.
- [x] **4. The row "Filter" in the Airspy's window.** Under Decimate: the slider with the Auto key. `DrawStage()` becomes a method that the LNA, the mixer and the filter share. The `gui-test` skill gets the row.

  *Tests:* in `AirspyPanelTest`: Auto on shows the chosen width and greys the slider out; off goes on from there; both ends of the slider at each rate; the decimation moves Auto; the Auto keys are in one column; the lock.

  Then, with `gui-test`: the window against plates AR1, AR2 and AR4, and with the real Airspy the images at the lower end of the span while the slider moves.

  *Done:* all tests pass, and the build has no warnings. In the app with the real Airspy, the window matches the plates at every rate, with decimation, with the filter and the gain set by hand, and while Baseband records. At 10 MS/s and a centre of 93.5 MHz, the image of 88.2 MHz on 88.8 is at −90 dB with Auto and at −62 dB with the firmware's 9.9 MHz. At 5.8 MHz, the lower end of the span is empty up to 92.5 MHz.
- [x] **5. Review** of the whole branch by the `reviewer` agent, with the commits of step 1. After its fixes, all tests once more, also with both sanitizers.

  *Done:* it found no crash, race, lost samples or broken design rule, and six small things. All were right and are fixed:
  - Auto compared the width that it needs with the rounded widths, so at 6 MS/s with 16× it was only 72 kHz wider than what is left of the span, not 100. It now goes by the real width of the step, and takes 3.4 MHz there, and 6.8 instead of 7.0 at 12 MS/s with 8×.
  - The test of the conversion to IQ had become 6 dB weaker, as the carrier is 6 dB lower. Now an image has to be 78 dB below the carrier again.
  - The filter at 3.95 MHz read 3.9 MHz, and 4.0 in the plates. Now it reads 4.0.
  - architecture.md said that no filter gives much more than 40 dB. Far below the span, it is 47 to 60 dB.
  - interfaces.md promised that every source marks a new gain or filter with `readjusted`. Only the HackRF's does, as only it has an IQ balancer.
  - A line was too long.

  It couldn't read the canvas, and the Airspy was in use, so it checked neither the plates nor the measurements.

  All tests pass afterwards in the normal build and with the thread sanitizer. With the address sanitizer one fails: `test_slice_holds_the_same_signals` at 10 MS/s, as that build is too slow to cut a slice out of 10 MS/s in real time. On `main` it fails too, so it isn't part of this feature. With the real Airspy, nothing was lost at any rate, nor at 2.5 MS/s with either sanitizer, which reported nothing.

`docs/features.md` and its screenshot follow in the wrap-up.

## Deviations from the plan
| Step | The plan said | Done instead | Why |
|---|---|---|---|
| 4 | imgui-bevel needs no change | `StopSlider` writes its text to ImGui's log, as ImGui's own sliders do | The tests read the width from that log |

## Checks for the user
- [ ] 12 MS/s with the Airspy and its cable where you normally have them: no bursts of garbage in the waterfall. They probably came from interference, when the cable ran close to the computer, and libairspy doesn't report them.
- [ ] Whether the lines of the Airspy's own disturb you at 12 MS/s (at the centre and 2 MHz on either side) and at 6 MS/s (1 MHz below the centre).
- [ ] Whether Auto is as conservative as you want it, with your antenna and your stations.
