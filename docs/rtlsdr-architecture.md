# RTL-SDR: architecture

Design: the canvas page "RTL-SDR · proposal", plates RT1 to RT3 and their notes. The measurements behind it: [rtl-sdr-investigation.md](rtl-sdr-investigation.md).

ImSDR receives with RTL-SDR sticks as it does with the HackRF and the Airspy R2: a window with the settings, a cog with the device, recordings of the full span or a slice. Built for and tested with the RTL-SDR Blog V3. The V4 is supported by what librtlsdr's code says, but nobody has tried it.

## What the user gets

| Setting | Values | At first |
|---|---|---|
| Gain | The tuner's 29 steps from 0 to 49.6 dB | 20.7 dB |
| Bias-T | On or off, never saved | Off |
| DC block | On or off | On |
| Rate | 16 rates from 0.96 to 3.2 MS/s, see [Rates](#rates) | 2.4 |
| Decimate | 1, 2, 4, 8 or 16 | 1 |
| Filter | 2.1, 2.8 or 6 MHz | 2.8 |
| PPM | −100 to 100, for the frequency only | 0 |

- The rows Rate, Decimate and Filter have the order of the Airspy's window. Rate is a `StopSlider` with ticks, as in the HackRF's.
- **Range:** 0.5 to 1766 MHz. Below 26.5 MHz the source switches to direct sampling by itself.
- **While a baseband recording locks the source,** Rate, Decimate, Filter and PPM can't change.
- **No IQ balancer.** There are no mirror images to remove.
- The hardware text in the status bar is "RTL-SDR · R820T tuner". There is no firmware to show. Before the first start it is only "RTL-SDR", as nobody has opened the stick yet.

## Rates

| Rates, MS/s | 28.8 MHz divided by | Why |
|---|---|---|
| 0.96, 1.152, 1.2, 1.44, 1.6, 1.8, 1.92, 2.4, 2.88, 3.2 | 30, 25, 24, 20, 18, 16, 15, 12, 10, 9 | All whole rates that divide the chip's clock evenly |
| 1.024, 1.536, 1.792, 2.048, 2.16, 2.56 | 28.125, 18.75, 16.07, 14.0625, 13.33, 11.25 | SDR++ and SoapyRTLSDR offer them too |

| Rate, MS/s | 0.96 | 1.2 | 1.44 | 1.6 | 1.92 | 2.4 | 2.56 | 2.88 | 3.2 |
|---|---|---|---|---|---|---|---|---|---|
| Clean span, MHz | 0.8 | 1.0 | 1.2 | 1.3 | 1.6 | 2.0 | 2.2 | 2.4 | 2.4 |
| USB, MB/s | 1.9 | 2.4 | 2.9 | 3.2 | 3.8 | 4.8 | 5.1 | 5.8 | 6.4 |
| One transfer of 32 KiB, ms | 17.1 | 13.7 | 11.4 | 10.2 | 8.5 | 6.8 | 6.4 | 5.7 | 5.1 |
| Reserve of 64 transfers, ms | 1092 | 874 | 728 | 655 | 546 | 437 | 410 | 364 | 328 |

- The clean span is where a signal is at most 5 dB weaker than in the centre, and false signals from outside are at least 20 dB down, with the 2.8 MHz filter. Up to 2.88 MS/s it is about 5/6 of the rate.
- **At 2.56 MS/s, every signal shows up three more times,** 30 to 39 dB weaker. The chip's resampler does that, and only at this rate.
- 3.2 MS/s lost nothing in any test. It shows no more than 2.88, because the chip's own filter cuts off there, but people look for it.
- The rates below 2.4 are for weak PCs and slow USB, and for small recordings with the samples as received. For a narrow span, decimating 2.4 MS/s is better: the edges are cleaner, and each halving gives about 3 dB more dynamic range, as the 8-bit samples are averaged.

### Filter
The tuner has three useful widths. ImSDR offers them all, and always sets one: by itself, the library would take 6 MHz at 2.88 and 3.2 MS/s, and let in much more from outside.

| Key | Asked of the library | At 2.4 MS/s |
|---|---|---|
| 2.8 MHz | 2,430,000 | The whole usable span, ±1.0 MHz. In its outer 0.2 MHz, stations from just outside show up 17 to 34 dB weaker |
| 2.1 MHz | 1,700,000 | Nothing from outside above −46 dB. ±0.9 MHz stay usable |
| 6 MHz | 6,000,000 | No more of the span than 2.8, and signals from just above it come in 10 dB stronger. For tests |

- The width isn't changed by the rate or the decimation: the tuner has nothing narrower. Below 1.92 MS/s the two hardly differ, as the chip's own filter does the work.
- A new width shifts the tuner's intermediate frequency, so the library tunes again: about 0.15 s, without a new run.
- Direct sampling goes past the filter, so the keys are greyed out there.

## HF

- **Below 26.5 MHz, direct sampling** through the Q input, with the digital AGC on. The gain slider is greyed out and reads "auto". The user's gain comes back above 26.5 MHz.
- 26.5 MHz, and not the usual 24: up to 25.85 MHz with the wider filter, and 26.2 with the narrower one, the tuner would receive another frequency, and nothing would say so.
- **Crossing 26.5 MHz begins a new run,** with the end `Restarting`, as a new rate does. So radios and their recordings go on. Switching takes 0.3 s downwards and 0.7 s upwards, and what arrives meanwhile belongs to neither frequency. So the picture stands still for that long. While a baseband recording locks the source, its frequency can't change, so no recording is cut.
- From 14.4 to 26.5 MHz, signals of 2.3 to 14.4 MHz appear mirrored, as strong as at their own place. The window says so in a line. Below 14.4 MHz, the opposite happens with signals of 14.4 to 28.3 MHz, which are mostly weaker.
- **The V4 needs none of this.** It converts HF up in front of its tuner, and librtlsdr sees to that. So there is no direct sampling, no new run, and gain and filter work everywhere. Until its first start, ImSDR takes it for a V3.

## Threads and data flow

```
USB thread (ours, in rtlsdr_read_async)  copies each transfer into a block, looks for losses
Control thread (one for all RTL-SDRs)    opens, tunes, sets the gain, starts and stops
Main thread                              settings and status
```

- `rtlsdr_read_async()` blocks, so the source brings its own thread, with the same realtime priority as those of libhackrf and libairspy. It ends when the run does.
- **Transfers:** 64 of 32 KiB, 16,384 samples each, see [Rates](#rates).
- The samples are `Cu8`, which the front-end, the recorder and SigMF know already, as the player uses it. A recording of the full span holds the bytes as received.
- The first 4 transfers of a run are thrown away: gaps came in the first 100,000 bytes. So is all that arrives after the run was told to end.

### Lost samples
The chip doesn't report them, so `RtlSdrLossMeter` finds them by the clock, on the USB thread:

- It counts how late the data is against its rate. Delays on the way only add to that, so the lowest value in a window of 0.25 s is steady.
- When three windows in a row are more than 1 ms later than before, that much was lost. The sample count goes on by as many, so everyone sees a gap of the true length, and Dropped counts one.
- A prototype was right to within 8 samples, for losses of 69 to 1142 ms, and had no false alarms.
- The gap is put where it was noticed, about 0.75 s after it happened.
- What it can't see: a loss of less than 1 ms, which is 2400 samples at 2.4 MS/s.

### Which block has which frequency
Today the session marks blocks with a new frequency once the call has returned. With this stick, the new frequency arrives 60 ms after the call begins, but it returns only after 95. While the user drags the picture, that would put about a third of the lines at the wrong place.

- So a tuning gets a time from which it holds. The session writes it before the call (`ExpectTuning()`), and `Deliver()` keeps the old one until then.
- For the RTL-SDR that is the start of the call plus 0.7 times the length of the last such call. For the HackRF and the Airspy it stays the end of the call. On HF it is 0.3 times: a call takes 27 ms there, and the new frequency arrives after 8.
- A drag retunes about ten times a second, as fast as the library allows.

### Calls that fail or lie
- Before each group of calls, `RtlSdrLibrary` makes a harmless one that may fail: `rtlsdr_set_agc_mode()` with the value that it already has. (`rtlsdr_set_testmode(dev, 0)` would switch the digital AGC off, as it writes to the same register.) It takes the error that comes after a pause. This matters most for the Bias-T, whose function would otherwise write garbage to the pins and report success.
- The library reports a frequency without a lock only on stderr. ImSDR never asks for one, as its range ends before that.

## Devices

- **Tuners:** the R820T and R820T2, which the library can't tell apart, and the V4.
- **The V4** is an R828D tuner whose USB strings are "RTLSDRBlog" and "Blog V4". librtlsdr itself goes by these strings, so ImSDR does too. `hasUpconverter` is the only thing that the rest of the code asks. Everything else is taken from the V3: gain steps, filters, rates, range. It stays marked as untested in `docs/features.md`.
- **Any other tuner** ends the run with "This RTL-SDR has a tuner that ImSDR doesn't support: E4000". That includes other sticks with an R828D, and the V4L, whose R828S librtlsdr 2.0.1 doesn't know. What to look at when adding one is in [Other sticks](rtl-sdr-investigation.md#other-sticks).
- **Serial numbers** are mostly 00000001. If two sticks have the same one, the later one in the list becomes "00000001 #2", also for its saved settings. Swapping two such sticks swaps their settings, except for the Bias-T.
- **Nothing is opened when a stick is plugged in,** unlike with the Airspy: there is no firmware version to read, and it would take a second and take the stick from the kernel's TV driver.
- **Bias-T:** a source always begins with it off, as with the other SDRs. It is switched off whenever a run ends, as the chip keeps it on otherwise. Once a stick was plugged in or unplugged, the switch itself goes off as soon as nothing is received, because nobody knows then which stick has this serial number. ImSDR never writes to the stick's EEPROM.

## Classes

New in `modules/sources/rtlsdr/`, in two libraries as with the Airspy: `imsdr_rtlsdr` and `imsdr_rtlsdr_panel`.

```cpp
class IRtlSdrDevice : public ISdrDevice
{
public:
	virtual const RtlSdrTuner& Tuner() const = 0; // its name, "R820T", and hasUpconverter: it receives HF too, so without direct sampling
	virtual void WakeUp() = 0; // the call that goes first. The others make it too, but then they take longer.
	virtual SdrResult SetSampleRate(uint32_t hz) = 0; // only while it doesn't receive
	virtual SdrResult SetFilter(uint32_t hz) = 0; // what the library is asked for, not the real width
	virtual SdrResult SetDirectSampling(bool isOn) = 0; // with the digital AGC. Only while it doesn't receive. Resets the gain.
	virtual SdrResult SetFrequency(uint32_t hz) = 0;
	virtual SdrResult SetGain(int tenthsOfDb) = 0;
	virtual SdrResult SetBiasTee(bool isOn) = 0; // stays on until it is switched off, also after closing
	virtual SdrResult Start(IRtlSdrReceiver& receiver) = 0;
};
```

| Class | Does |
|---|---|
| `IRtlSdrLibrary`, `RtlSdrLibrary` | librtlsdr, with the USB thread and the call that goes first |
| `RtlSdrSettings` | The settings, their limits and their JSON |
| `RtlSdrSession` | Applies them, and marks the blocks |
| `RtlSdrLossMeter` | Finds losses. Knows nothing of the device: it gets times and sample counts |
| `RtlSdrSource`, `RtlSdrPanel` | As with the Airspy |

Changed in the shared code:
- **`SdrSession`:** the time from which a tuning holds, and whether the device is opened when it is plugged in.
- **`SdrSource`:** the hardware text comes from a virtual method, as "fw …" doesn't fit. And `Tune()` can begin a new run, if the kind of device says that it needs one.
- **`SdrDeviceRows`:** the last row of the popover gets its whole text from the panel, for the same reason.
- **`SdrProvider`:** the source picker shows the last four digits of a serial number, and "0001 #2" for the second stick with the same one.
- **`RunEnd::Restarting`:** no longer means only a new rate or decimation, so its comment and interfaces.md change.
- **`CorrectionKeys`:** can leave out the IQ balancer.
- **`SampleRateSlider`:** the Rate row of the HackRF's window, now shared.

`librtlsdr-dev` joins the `apt install` command in the README.

## Tests

- **Loss meter:** simulated arrivals with jitter, a clock 100 ppm off, stalls that the transfers cover, and losses from 1 ms to 2 s.
- **Tuning times:** a fake device whose samples change during the call. No block may get a frequency that it wasn't received with.
- **Source, with `FakeRtlSdr`:** the order of the calls, crossing 26.5 MHz both ways with gain and filter set again, a V4 on HF without direct sampling, the Bias-T off in a new source and after every run, equal serial numbers, an unsupported tuner, and the lock.
- **`RtlSdrLibrary`, with a stand-in for librtlsdr:** which sticks it lists and opens, its errors, the harmless call after a pause, and that nothing arrives once it was told to stop.
- **Panel, with `ImGuiTester`:** all rows, also greyed out on HF and while locked, and the narrowest sidebar.
- **Real device:** `imsdr_rtlsdr_tool <seconds>`, like those for the HackRF and the Airspy. All rates without losses, both filters, retuning, and HF.
- **UI:** the `gui-test` skill against plates RT1 to RT3. The player moves down one row in the source picker, for `tests/long_run/controls.py` too.

## Decisions

| | Decided | Not taken |
|---|---|---|
| Rates | 16, from 0.96 to 3.2 MS/s, on a slider with ticks | Only the eight most useful ones. Any rate, typed in |
| HF | On by itself below 26.5 MHz | A key |
| Filter | Keys for 2.1, 2.8 and 6 MHz, the last for tests | No setting, or without 6 MHz |
| Lost samples | Found by the clock | Not at all |
| The tuner's automatic gain | Not offered, as it clips near strong stations | A key Auto |
| Other tuners | Refused, except for the V4 | Refusing the V4 as well, or letting all run untested |
| IQ balancer | None, as there are no mirror images | |
