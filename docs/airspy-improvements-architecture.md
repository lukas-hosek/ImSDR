# Airspy improvements: architecture

Design: the canvas page "Airspy rates and filter · proposal", plates AR1 to AR5 and their notes. The measurements behind it: [airspy-images-report.md](airspy-images-report.md).

The feature has two parts:
- **Done,** as the first commits of the branch: the conversion to IQ no longer makes mirror images of clipped signals, the ADC meter ends where the signal clips, and the default gain is Sensitive 10.
- **Designed here:** the sample rates 12 and 6 MS/s next to 10 and 2.5, and a slider for the tuner's filter in the Airspy's window, with an automatic setting that keeps out most images.

## Sample rates

| Rate | Asked of libairspy | Over USB with packing | Without | Queue of 8 transfers, packed |
|---|---|---|---|---|
| 12 MS/s | 24,000,000 | 36 MB/s | 48 MB/s, too much | 33 ms |
| 10 MS/s | 10,000,000 | 30 MB/s | 40 MB/s | 39 ms |
| 6 MS/s | 12,000,000 | 18 MB/s | 24 MB/s | 66 ms |
| 2.5 MS/s | 2,500,000 | 7.5 MB/s | 10 MB/s | 157 ms |

- **The firmware has 12 and 6 MS/s, but doesn't list them.** It also has 4.096 MS/s, which isn't offered: it adds nothing between 2.5 and 6.
- **libairspy takes an unlisted rate as that of the real samples,** so twice the span. While its sample type is IQ, it doubles the number itself. ImSDR sets the type to real samples in `Start()`, after the rate. In a prototype, the first run at 12 MS/s was refused because of that. By libairspy's code, asking for 6 MS/s would silently give 12. So `AirspyLibrary::Open()` sets the sample type, before anything else, and `SetSampleRate()` doubles the unlisted rates. `IAirspyDevice` still speaks of the rate of the span.
- **USB packing is always on,** and no longer a setting. The samples are the same with and without it, and at 12 MS/s 7 % of them were lost without it. `AirspyLibrary::Open()` switches it on once, since both libairspy and the firmware keep it until the device is closed. Firmware older than 1.0.0-rc6 refuses it, and is used without it.
- **Old firmware:** 12 and 6 MS/s came with 1.0.0-rc7 (April 2016), and every release since has them. Older firmware refuses the rate, and libairspy returns only `AIRSPY_ERROR_LIBUSB`, as it does for an unplugged device. So `AirspyFirmwareHasRate(firmware, sampleRate)` decides it from the version, which ImSDR reads as soon as the device is plugged in. Two things use it:
  - the header of the window says "firmware too old" in the warning colour, as soon as such a rate is picked and until another one is. That is the panel's `Warning()`, so it shows folded or open;
  - a run at such a rate ends before the device is asked, with "12 MS/s needs firmware 1.0.0-rc7 or newer, but this Airspy has 1.0.0-rc6" in the status bar.

  A version is too old if it begins with "0." or is a 1.0.0-rc below 7. One that ImSDR can't read counts as new, and then the device decides. The keys aren't greyed out. All this comes from the firmware's source and release notes; only 1.0.0-rc10-6 was tested.

Nothing changes in the DSP: the conversion to IQ doesn't depend on the rate, and the HackRF already uses the same path at up to 20 MS/s. The prototype received through the app's own source, at 100 MHz and Sensitive 10:

| Rate | Time | Samples per second | Lost | Fullest queue of the front-end |
|---|---|---|---|---|
| 12 MS/s | 10 s | 12,002,428 | 0 | 2.2 % |
| 6 MS/s | 6 s | 5,999,745 | 0 | 4.3 % |

12 MS/s with a decimation of 16, 10 MS/s with 5 retunes per second and 2.5 MS/s lost nothing either.

### Garbage in the samples
In one place, bursts of about 8000 samples arrived as garbage, at 12, 10 and 6 MS/s, and libairspy reported nothing. The likely cause is interference: the USB cable ran close to the computer there. Since the Airspy was moved to another port, there were none in 102 s at 10 MS/s and 67 s at 12, also after many changes of the rate. So it isn't a property of 12 MS/s, and no reason to leave it out. Finding such bursts and counting them as lost samples isn't part of this feature.

### Lines of the device's own
Measured with the terminator, in the real samples. In ImSDR they are 6 dB lower. They stay at their place in the span whatever it is tuned to, and are the same at Sensitive 0 and 10, and with and without USB packing. Some change by a few dB from start to start:

| Rate | Strongest lines, from the centre | Others |
|---|---|---|
| 12 MS/s | −2 and +2 MHz: −63 to −71 dBFS. 0: −66 or −85 dBFS, depending on the start | 13, at most −83 dBFS, mostly at whole MHz |
| 10 MS/s | 0: −83 dBFS | 2, at −96 dBFS |
| 6 MS/s | −1 MHz: −65 to −68 dBFS | 35 or more, at most −83 dBFS |
| 2.5 MS/s | +1.246 MHz, at the edge: −74 dBFS | About 30, at most −78 dBFS |

They come with these rates, and ImSDR doesn't remove them. `architecture.md` gets this table.

## The tuner's filter

The tuner has a low-pass filter with 64 steps in front of the converter. The span is mirrored there, so the filter's width counts from the **upper** edge of the span, and a narrower filter weakens the **lower** end.

### Registers
- Register 10 is `0xB0 | (15 − step % 16)`, and register 11 is `0x0F | {0xE0, 0x80, 0x60, 0x00}[step / 16]`. `airspy_r820t_write()` of libairspy writes them.
- The lower half of register 11 sets a separate high-pass filter. It only weakens the upper edge of the span, so it stays at the firmware's value and isn't offered.
- **The firmware sets the filter at every start.** Read back from the device: a step that was written before the start is gone after it, and one that is written while it receives stays through tuning and new gains. So ImSDR writes it right after each start.
- The two writes take 3.7 ms. What was received with the firmware's filter was always within the first transfer of the run, which is thrown away, but at 12 MS/s only just: 3.8 of 4.1 ms. If it ever takes longer, the run begins with the firmware's filter for a moment, which does no harm.

### Widths
Where each step is 3 dB down, in MHz. Measured on this device with a 50 Ω terminator, from the tuner's own noise at 12 MS/s and three frequencies. For six of the steps, the 88.2 MHz station gave the same within 0.1 MHz:

| Steps | |
|---|---|
| 0–15 | 2.07, 2.10, 2.14, 2.18, 2.21, 2.25, 2.29, 2.34, 2.37, 2.42, 2.46, 2.51, 2.56, 2.62, 2.66, 2.72 |
| 16–31 | 2.78, 2.84, 2.90, 2.96, 3.03, 3.10, 3.18, 3.26, 3.34, 3.42, 3.52, 3.62, 3.72, 3.83, 3.95, 4.07 |
| 32–47 | 5.77, 5.87, 5.97, 6.07, 6.16, 6.27, 6.38, 6.49, 6.62, 6.73, 6.85, 6.99, 7.11, 7.26, 7.40, 7.55 |
| 48–63 | 7.69, 7.86, 8.03, 8.21, 8.39, 8.59, 8.78, 9.00, 9.23, 9.45, 9.71, 9.95, 10.24, 10.52, 10.82, 11.13 |

- There is nothing between 4.1 and 5.8 MHz.
- Shown with one decimal, they are 52 different widths. Only these are offered, each with the step that is closest to it. Auto goes by the real width of that step.
- About 9 % above its width, the filter has weakened a signal by 35 dB.
- With every filter, the uppermost 0.4 MHz of the span are weaker.
- Another Airspy's filter may differ by a step or so.

**The slider** has the widths from half the rate to the whole rate. A narrower one would cut off the centre, where the tuning starts.

### Auto
Auto is a little conservative: a weaker lower end of the span is better than images there. Without decimation, it is the widest filter that weakens a signal by more than 30 dB right at the edge, and by about 40 dB or more from 0.2 MHz below it. At 6 MS/s, only one that cuts off a third of the span would do that, so there it is the next wider one:

| Rate | Auto | The firmware's own | What Auto does |
|---|---|---|---|
| 12 MS/s | 10.8 MHz, step 62 | 11.1 MHz, step 63 | The firmware's, which is the widest there is, weakens a station 0.2 MHz below the span by 36 to 39 dB, this one by 45. Weakens the lowest 1.2 MHz instead of 0.9 |
| 10 MS/s | 9.2 MHz, step 56 | 9.9 MHz, step 59 | A station 0.2 MHz below the span is weakened by more than 40 dB, instead of 8. Weakens the lowest 0.8 MHz |
| 6 MS/s | 5.8 MHz, step 32 | the same | Lets in images from up to 0.3 MHz below the span. The next narrower filter has 4.1 MHz |
| 2.5 MS/s | 2.3 MHz, step 6 | 2.1 MHz, step 0 | Weakens the lowest 0.2 MHz instead of 0.4. Still keeps out what lies below |

**With decimation,** only the middle of the span is left, up to `rate / 2 + rate / (2 · decimation)` from the upper edge. Auto then takes the narrowest filter that is at least 0.1 MHz wider than that, and never one wider than without decimation. At 10 MS/s with 2×, that is 7.7 MHz.

This takes load off the converter when a strong station lies below what is left of the span. Measured with 88.2 MHz between the two filters, at a centre of 91.7 MHz:

| Sensitive | 9.2 MHz: peak | Noise floor | 7.7 MHz: peak | Noise floor |
|---|---|---|---|---|
| 10 | −15.4 dBFS | −98.0 dB | −21.8 dBFS | −98.4 dB |
| 12 | −6.3 dBFS | −92.1 dB | −12.7 dBFS | −93.6 dB |
| 13 | clips | −76.8 dB | −7.4 dBFS | −89.2 dB |
| 14 | clips | −66.2 dB | −4.0 dBFS | −85.1 dB |

It gains about 6 dB, two levels. Where a strong station lies elsewhere, it changes nothing.

## Classes

### Settings: `AirspySettings`
```cpp
double sampleRate = 10'000'000; // one of kAirspySampleRates: 12, 10, 6 and 2.5 MS/s
double filterWidth = 0;         // Hz, 0 = automatic
```

- `filterWidth` is what the user wants, and stays when the rate changes. `AirspyFilterWidth(settings)` is what the device gets: Auto's, or the one closest to the wish that the rate has. So 9.9 MHz becomes 6.0 at 6 MS/s, and 9.9 again back at 10.
- `AirspyFilterWidths(sampleRate)` gives the stops of the slider, and `AirspyFilterStep(width)` the step for the device. They are plain functions of the settings, in `AirspySettings.cpp` with the table, so that they are tested without a device.
- It is saved per device as the other settings are, and Reset brings back Auto.
- **Locked** during a baseband recording, like the HackRF's filter: `AirspySource::KeepLocked()` keeps it.
- A new filter doesn't need a new run. With Auto, a new rate or decimation can change it, and those begin a new run anyway.
- It isn't part of the hardware description in recordings, as with the HackRF.

### Device: `IAirspyDevice`
- `SetPacking()` goes away, and with it `AirspySettings::usbPacking`, its lock, and the new run that a change needed.
- New: `SetFilter(int step)`, "only while it receives: a start brings back the firmware's own". It writes both registers. `AirspyFilterRegisters(step)` computes them, as a function that can be tested.
- `AirspySession::DeviceState` gets the step. `StartDevice()` starts the device, then sets the filter. `ApplySettings()` sets it when it has changed, except before the start.
- If it can't be set, the run ends with "Could not set the filter", as with the other settings. `SdrSession` stops only a device whose `StartDevice()` has succeeded, so when the filter fails there, `StartDevice()` stops the device itself.

### Panel: `AirspyPanel`
- **Rate:** keys, as today. They lose their unit, which moves behind them with `bevel::Form::Unit`, because four keys with it don't fit.
- **Filter:** a row of its own under Decimate, above the text about the span. It is a `StopSlider` with an "Auto" key at its end, like the rows of the LNA and the mixer. `DrawStage()` becomes a method that both use; the difference is that the filter's slider shows its width while Auto is on. The key's tooltip says "Chosen by the rate and the decimation". When Auto is switched off, the slider goes on from the width that was chosen.
- **USB packing** disappears from the popover.
- **`Warning()`:** "firmware too old", see [Sample rates](#sample-rates).
- In imgui-bevel, `StopSlider` writes its text to ImGui's log, so that tests can read it. The window becomes one row taller.

## Tests
- **Settings:** the stops of each rate lie between its half and the whole, and no two read the same. Auto for every rate and decimation. A wish survives a change of the rate. Saving and loading, also of values that don't exist.
- **Firmware:** the releases from 0.9.9 to 1.0.0-rc10-6, 1.0.0 and unreadable versions, with every rate.
- **Registers:** steps 0, 32, 56, 59 and 63 against the values that were read from the device: `BF EF`, `BF 6F`, `B7 0F`, `B4 0F` and `B0 0F`.
- **Source, with `FakeAirspy`:** the filter is set after the start, and again in every run. A change by hand sends only the filter, without a new run. It is locked during a recording. With old firmware, 12 and 6 MS/s end the run with the error, and the device never gets the rate. A rate that the device itself refuses ends it too.
- **Panel, with `ImGuiTester`:** the four rate keys, also in the narrowest sidebar, Auto off and the slider, the popover without USB packing, everything locked, and the warning in the header, which goes away with another rate.
- **Real device:** `imsdr_airspy_tool` gets an option for the filter. All four rates have to run without losses and at the right speed, which also shows a mistake with libairspy's doubling. That needs two runs in a row on an open device.
- **UI:** the `gui-test` skill, against plates AR1 to AR4. Its SKILL.md gets the new row and rates. The long run doesn't use the Airspy, so nothing changes there.
