# Airspy R2: implementation plan

How ImSDR gets its second SDR, on the branch `airspy`. The design of its window is on the [design canvas](https://claude.ai/artifact/2fVgqepxZ9UqzaCMDPEhWG), plates T to V. This file has the order of the work, the checks, the progress, and where the work deviated from the plan. It is deleted when everything is done.

**Progress:** all 5 steps done. What is left are the [checks for the user](#checks-for-the-user).

## Decisions

- Full-span recordings contain the IQ from our own conversion, as ci16. libairspy's own has images of up to −28 dB near the edges
- The conversion runs in the thread in which libairspy hands over its blocks
- What the HackRF and the Airspy have in common moves into shared classes
- The gain has three modes: Sensitive (the default), Linear and Manual. USB packing is on by default
- The Airspy Mini isn't supported

## Rules for the work

1. Take the steps in order. A step is done when it builds without warnings, its own check and all earlier tests pass, and the documents match the code.
2. Then tick the step here, update **Progress**, and make one local commit on `airspy`: a single line in the past tense, no attribution. Never push.
3. If the work departs from this plan, add a line to [Deviations from the plan](#deviations-from-the-plan) when the decision is made. Ask first if it changes something the user decided, or that the canvas shows.
4. A check that can't be run is never ticked. It goes to [Checks for the user](#checks-for-the-user).
5. The Bias-T stays off with the real device, because it puts voltage on the antenna.
6. Build in `/dev/shm`, as long as the repository's disk is failing: `cmake -S . -B /dev/shm/imsdr-build`. Sanitizer builds go there too.
7. The chapter "Time axis on the waterfall" in `continuation-work.md` isn't part of this work, and stays uncommitted.

## Steps

- [x] **1. Shared SDR classes.** What any SDR needs moves from `sources/hackrf/` to `sources/sdr/`: `SdrControl`, `SdrSession`, `SdrRequest`, `SdrReport`, `SdrSource`, `SdrProvider`, `ISdrDevice`, `ISdrLibrary`. The panel gives the ADC meter's scale, the text of the span and the shortened serial number to `modules/panels/`. The HackRF behaves as before.
  *Check:* `HackRfSourceTest`, `HackRfPanelTest` and `FakeHackRf` pass without a change; the thread sanitizer; `imsdr_hackrf_tool` with the real HackRF gives the same result before and after.
  *Measured:* 20 s at 20 MS/s, 12 s at 8 MS/s with 5 retunes a second, 8 s at 2 MS/s. Nothing lost, the first samples after 51, 81 and 177 ms, with both versions. At 20 MS/s the tool itself sometimes ends at once, also with the old version: it doesn't wait until the source says that it is running.
- [x] **2. Real samples to IQ, in `dsp/`.** `RealToIqConverter`: int16 real in, ci16 IQ out at half the rate. A shift by a quarter of the rate, then a half-band filter that leaves the inner 95 % of the span free of images. `MeasureLevel()` for real samples.
  *Check:* equal to the Python reference, also with other block lengths; the spectrum the right way round; the images suppressed; the cost in `imsdr_benchmark`.
  *Measured:* images below −78 dB up to 0.475 of the rate on both sides. For a span of 10 MHz, the conversion takes 3.2 % of a core and the level 0.2 %.
- [x] **3. The source, `sources/airspy/`.** Settings, session, source, the calls to libairspy, a fake device for the tests, and `imsdr_airspy_tool`. What it shares with `imsdr_hackrf_tool` moves into one place, and waits until the source is running.
  *Check:* the new tests, both sanitizers, no allocation in the receiving thread, and the real Airspy: both rates, with and without packing, while retuning, with decimation. FM stations appear at their true frequencies, the right way round, with no mirror images.
  *Measured:* 60 s at 10 MS/s and 20 s at 2.5 MS/s, each with and without packing, 20 s with 10 retunes a second at both rates, and decimation by 4 and 16. Nothing lost, the first samples after 137 to 160 ms, stopped within 23 ms. FM stations are at the same, true frequencies with three different centres and at both rates. No signal has an image on the other side of the centre above the noise, which is at about −80 dB. Both sanitizers pass the tests. The tool itself can't run at 10 MS/s with the thread sanitizer, because the conversion is then too slow for a realtime thread and the system kills it.
  *Found in step 5:* at 10 MS/s, stations up to 1 MHz below the span appear folded into its lowest 1 MHz, 7 to 44 dB weaker. The device does that before its samples reach the PC, so no software can remove it. The upper edge and the span at 2.5 MS/s are clean.
- [x] **4. Two additions to imgui-bevel's `Form`.** Keys at the right end of a row, for Auto, and a key row that moves left when its keys don't fit, for the gain mode in the narrowest sidebar.
  *Check:* tests with `ImGuiTester`, and all existing panel and UI tests.
  *Measured:* the keys end exactly at the right end of the row, at scales from 1 to 2, and the rows with and without keys are equally tall. The windows of the HackRF, the radio and the recorder look as before, also in the narrowest sidebar.
- [x] **5. The window.** `AirspyPanel` as on the canvas, `RegisterAirspy()`, and the Airspy in the source picker between the HackRF and the player.
  *Check:* the new tests, then the app with the real Airspy: FM stations in stereo with RDS, at both rates and in all gain modes, every control except the Bias-T, locking, a full-span recording and its playback. The window compared with the plates.
  *Measured:* RDS with the station's name at both rates and in all three gain modes, and stereo at both rates, on 95.7 MHz. Stereo with RDS also on 93.7, 94.6, 98.7 and 99.7 MHz; 92.6 and 96.6 MHz broadcast in mono. Every control but the Bias-T does what it says, also while it receives. During a recording, Rate, Decimate, USB packing, PPM and Reset are greyed out. 11 s of the full span at 10 MS/s are valid SigMF and play back with RDS. Nothing was lost, also while the HackRF was looked for at the same time, and Vulkan's validation had nothing to say. The rows are where the plates have them, also in the narrowest sidebar.
  *Found:* at the default level of 14, the strong stations here overload the receiver. The noise floor is then 20 to 25 dB higher, with a ripple every 100 kHz, and the ADC meter reaches its last part. At level 11 that is gone.

## Deviations from the plan

| Step | The plan said | Done instead | Why |
|---|---|---|---|
| 1 | `Open()` moves to `ISdrLibrary` | It stays in `IHackRfLibrary`; each kind of device adds its own | It returns the device's own interface, and `FakeHackRf` wasn't to change |
| 1 | Hooks `TunerRange` and `AddLosses` in `SdrSource` | The range is a constant in the types, and the HackRF adds its losses in `GetStatus()` | Simpler, and the status is already needed in the base class's constructor, which can't call a hook |
| 1 | `KeepLocked` and `NeedsNewRun` decide everything | The shared class handles the rate, the decimation and the PPM, the hooks only what else the device has | Every SDR has these three |
| 1 | Hooks for the session as listed | One more, `MarkBlock()` | Only the HackRF marks blocks with its losses and with a new gain |
| 3 | Nothing about the start of a run | The first transfer of each run is thrown away | It holds up to 5 ms of silence until the tuner is ready, and with USB packing sometimes garbage near full scale. That left a line at the centre of the spectrum |
| 3 | Hooks for the session as listed | One more, `OnRunEnded()` | It switches the Bias-T off, however the run ended |
| 3 | `HackRfSettings` and the player don't change | `LimitDecimation()`, `NearestSampleRate()` and `SdrCalls`, which makes only the calls for what has changed, are now shared | The Airspy needs the same |
| 3 | `FakeHackRf` stays as it is | It and `FakeAirspy` are built on a common `FakeSdr` | Most of it was the same. It was unchanged during step 1, which it had to check |
| 4 | A key row moves left when its keys don't fit | Only when they are more than 4 px too wide | The Decimate row is 2 px too wide in the narrowest sidebar. It would be out of line with the rows around it by that much, and nobody sees 2 px in the window's padding |
| 5 | The gain mode is a `SegmentedControl` | A `KeyGroup` in a `Form::KeyRow`, which looks the same | It tells which key is under the mouse, for the tooltips, and every other choice in the panels is made like that |
| 5 | The Airspy's popover on its own | The rows Serial, PPM and Reset are now `SdrDeviceRows` in `modules/panels/`, and the HackRF uses them too | They are the same for both. `HackRfPanelTest` passes without a change |
| 5 | The box of USB packing always says "on" | It says "on" or "off" | As all other boxes in the app do |
| After 5 | The dashed mark on the ADC meter is where the HackRF has it, 6 dB below the converter's highest value | It is at 14 dB. The HackRF keeps its own | The user's decision, after using it. It fits what step 5 found: strong stations overload the receiver before they fill the converter |

## Checks for the user

- [ ] Run the app at random for at least half an hour (`.venv/bin/python -m tests.long_run`), once the disk is replaced. It needs 50 GB of free space, so it can't run in `/dev/shm`.
- [ ] Unplug the Airspy and plug it in again while it receives, and while it records.
- [ ] Switch on the Bias-T with something on the antenna port that needs it.
