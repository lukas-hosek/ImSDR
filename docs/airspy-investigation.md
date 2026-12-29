# The Airspy R2: how it behaves

What we found out about the Airspy R2, its firmware and libairspy while building ImSDR's support for it, and what ImSDR does about each point. [architecture.md](architecture.md) describes how the source works now, and [airspy-images-report.md](airspy-images-report.md) has the full story of the images in the FM band.

**What this is based on**
- One Airspy R2 with firmware 1.0.0-rc10-6 (May 2020), the newest release, and libairspy 1.0.11 from Ubuntu 24.04. Measured in December 2026 with an antenna, and with a 50 Ω terminator where only the device itself mattered.
- The sources of the [firmware](https://github.com/airspy/airspyone_firmware) and of [libairspy](https://github.com/airspy/airspyone_host). What is marked **(source)** was only read there, and not tried on a device.

## Overview

| Quirk | In ImSDR |
|---|---|
| [12, 6 and 4.096 MS/s exist, but aren't listed](#hidden-rates) | 12 and 6 are offered |
| [libairspy counts an unlisted rate as twice the span](#asking-for-a-hidden-rate) | Sample type set first, number doubled |
| [Old firmware lacks these rates, and the error doesn't say so](#firmware-versions) | Decided by the version, with a clear message |
| [USB packing is off by default, and 12 MS/s needs it](#usb-packing) | Always on |
| [The filter counts from the upper edge of the span](#what-the-filter-does) | A slider that knows it, with Auto |
| [The firmware's own filter lets images in](#the-filter-that-the-firmware-chooses) | Auto takes a narrower one at 10 MS/s |
| [With decimation, the filter could be narrower if the kept part weren't in the middle](#the-filter-with-decimation) | Tuned lower, and shifted back |
| [Every start resets the filter](#setting-the-filter) | Set again after each start |
| [The signal clips at −3.6 dB, not at full scale](#hidden-clipping) | The meter ends there |
| [libairspy's IQ has images near the edges](#from-real-samples-to-iq) | Own conversion |
| [The first milliseconds are silence or garbage](#the-first-transfer) | Thrown away |
| [Losses in the device aren't reported](#lost-samples) | **Can't be detected** |
| [Lines of its own in the spectrum](#lines-of-its-own) | Learned and subtracted, but not at 2.5 MS/s |
| [The Bias-T stays on after the program ends](#bias-t) | Switched off after every run |
| [Below a limit that depends on the rate, the tuner doesn't lock](#lowest-frequency) | The range begins at 26.7 MHz |
| [An Airspy Mini looks like an R2](#the-airspy-mini) | **Not handled** |

## How it samples

The tuner (R820T2) doesn't deliver I and Q. It moves the span to an intermediate frequency (IF), and a single 12-bit converter samples that at **twice the rate of the span**: 20 million real samples per second for 10 MS/s. Most quirks below follow from this:

- The centre of the span is at an IF of half its width, 5 MHz at 10 MS/s. The tuner's oscillator is above the signal by as much, so the span arrives **mirrored**: its upper edge is at 0 Hz, and its lower edge at half the converter's rate.
- What lies below the span is beyond that limit, and gets **folded back** into it. A station 0.3 MHz below the lower edge appears 0.3 MHz above it. Only an analog filter in front of the converter can prevent that.
- I and Q come from the same samples, so there is no imbalance between them. The converter's DC offset ends up at the edge of the span, so there is no DC spike at the centre either.

**In ImSDR:** the source has neither a DC block nor an IQ balancer. The conversion turns the span upright.

## Sample rates

### Hidden rates

The firmware has two tables of rates. `airspy_get_samplerates()` shows only the first one:

| Rate | Listed | Real samples per second | IF | Filter step the firmware sets |
|---|---|---|---|---|
| 12 MS/s | no | 24 million | 6 MHz | 63 (11.1 MHz) |
| 10 MS/s | yes | 20 million | 5 MHz | 59 (9.9 MHz) |
| 6 MS/s | no | 12 million | 3 MHz | 32 (5.8 MHz) |
| 4.096 MS/s | no | 8.192 million | 2.048 MHz | 25 (3.4 MHz) |
| 2.5 MS/s | yes | 5 million | 1.25 MHz | 0 (2.1 MHz) |

There is nothing in between: any other number is refused (source). Why the three are hidden, we don't know.

The hidden rates work as well as the others. In 20 s each, nothing was lost at 12,000,317, 9,998,376, 6,000,446 and 2,499,288 samples per second. A run for hours is still to be done.

**In ImSDR:** 12, 10, 6 and 2.5 MS/s, in `kAirspySampleRates`. 4.096 is left out, because it adds little between 2.5 and 6. The rates are fixed in the code, and the device isn't asked for its list.

### Asking for a hidden rate

libairspy sends a listed rate as its number in the list. Any other is sent as a value in kHz, which the firmware compares with the rate of the **real** samples (source). libairspy doubles the value itself, but only while its sample type is IQ, which it is after opening. So the same call means two things:

| Sample type | `airspy_set_samplerate(12'000'000)` gives |
|---|---|
| IQ | 12 MS/s |
| Real | 6 MS/s |

**In ImSDR:** `AirspyDevice` sets the sample type as soon as the device is open, before any rate. `SetSampleRate()` then asks for 24,000,000 and 12,000,000 to get 12 and 6 MS/s, and leaves 10 and 2.5 as they are, because they are listed.

### Firmware versions

From the sources of all tagged versions:

| Version | Date | 12, 6 and 4.096 MS/s | USB packing | Also |
|---|---|---|---|---|
| 1.0.0-rc3, rc4 | January, March 2015 | no | no | Filter step 56 at 10 MS/s |
| 1.0.0-rc5 | May 2015 | no | no | Filter step 59. Takes an external clock |
| 1.0.0-rc6 | July 2015 | no | yes | |
| 1.0.0-rc7 to rc10 | April to September 2016 | yes | yes | |
| **1.0.0-rc10-6** | May 2020 | yes | yes | Tested. Another clock for the tuner |
| Not released | August 2020 | yes | yes | Tunes with less arithmetic, see [Lowest frequency](#lowest-frequency) |

- A device that refuses a rate answers with a failed USB transfer. libairspy returns `AIRSPY_ERROR_LIBUSB`, the same as for a device that was unplugged.
- The full version is text like `AirSpy NOS v1.0.0-rc10-6-g4008185 2020-05-08`.
- The unreleased changes aren't worth flashing. They speed up the arithmetic for tuning and set up the clock chip a little differently. They have no new rates.

**In ImSDR:** `AirspyFirmwareHasRate()` decides by the version, before the device is asked. If it is too old, the header of the window says "firmware too old" as soon as 12 or 6 MS/s is picked, and Play ends with "12 MS/s needs firmware 1.0.0-rc7 or newer, but this Airspy has 1.0.0-rc6". A version that can't be read counts as new, and then the device decides. This was only tested with a simulated old version.

## USB packing

Without packing, each 12-bit sample takes 16 bits on USB. With it, 8 samples fit into 12 bytes. The samples are the same.

| Rate | Packed | Not packed |
|---|---|---|
| 12 MS/s | 36 MB/s | 48 MB/s |
| 10 MS/s | 30 MB/s | 40 MB/s |
| 6 MS/s | 18 MB/s | 24 MB/s |
| 2.5 MS/s | 7.5 MB/s | 10 MB/s |

- **libairspy switches it off** whenever it opens the device, and refuses to change it during a run.
- **12 MS/s needs it.** 48 MB/s don't fit through USB 2.0. Without packing 7 % of the samples were missing, and libairspy reported no loss.
- **It makes the reserve shorter.** libairspy uses smaller transfers for it, with 98,304 real samples instead of 131,072. Its queue holds 8 of them: 39 ms at 10 MS/s, instead of 52.
- **libairspy unpacks slowly.** Its package can only use SSE2, and it turns the values into signed ones in a second pass: about 1.1 % of a core at 10 MS/s, on a Core i7-5820K. With the sample type `AIRSPY_SAMPLE_RAW` it delivers the bytes as they came from USB, and AVX2 unpacks them in 0.24 %.

**In ImSDR:** always on, without a setting, and `dsp::UnpackRealSamples()` does the unpacking. Firmware that can't pack is used without it, which only concerns versions that don't have 12 MS/s either.

## The tuner's filter

### What the filter does

- It is a low-pass filter for the IF, in front of the converter. As the span is mirrored there, its width counts **from the upper edge of the span**, and a narrower one weakens only the **lower** end. It can't be moved to the centre.
- It has 64 steps. Below, where each of them has weakened a signal by 3 dB, in MHz, measured from the tuner's own noise with a terminator:

  | Steps | Width |
  |---|---|
  | 0–15 | 2.07, 2.10, 2.14, 2.18, 2.21, 2.25, 2.29, 2.34, 2.37, 2.42, 2.46, 2.51, 2.56, 2.62, 2.66, 2.72 |
  | 16–31 | 2.78, 2.84, 2.90, 2.96, 3.03, 3.10, 3.18, 3.26, 3.34, 3.42, 3.52, 3.62, 3.72, 3.83, 3.95, 4.07 |
  | 32–47 | 5.77, 5.87, 5.97, 6.07, 6.16, 6.27, 6.38, 6.49, 6.62, 6.73, 6.85, 6.99, 7.11, 7.26, 7.40, 7.55 |
  | 48–63 | 7.69, 7.86, 8.03, 8.21, 8.39, 8.59, 8.78, 9.00, 9.23, 9.45, 9.71, 9.95, 10.24, 10.52, 10.82, 11.13 |

- There is nothing between 4.1 and 5.8 MHz.
- About 9 % above its width, a filter weakens a signal by 35 dB. Far outside it is 47 to 60 dB with any step, so a very strong station can always leave a faint image.
- The uppermost 0.4 MHz of every span is weaker. That comes from a separate high-pass filter, which can only be made to cut off more.
- The tuner calibrates its filter at every start (source). Another Airspy may differ by a step or so.

**In ImSDR:** the slider Filter offers the 52 widths that differ when written with one decimal, from one that reaches down to the centre of what is shown up to the whole rate. A narrower one would cut off the centre. The high-pass filter stays as the firmware sets it.

### The filter that the firmware chooses

It is made for the widest span, not for a clean one. This is how strong a station still is, compared with one in the middle of the span:

| Rate | Filter | 0.5 MHz inside the lower edge | 0.2 MHz below the span | 0.5 MHz below |
|---|---|---|---|---|
| 12 MS/s | Firmware and Auto, 11.1 MHz | −10 dB | −36 dB | −44 dB |
| | 10.8 MHz | −25 dB | −45 dB | −44 dB |
| 10 MS/s | Firmware, 9.9 MHz | +2 dB | **−8 dB** | −18 dB |
| | Auto, 9.4 MHz (estimated from the others) | −4 dB | −30 dB | −40 dB |
| | 9.2 MHz | −10 dB | −51 dB | −41 dB |
| 6 MS/s | Both, 5.8 MHz | +1 dB | −27 dB | −40 dB |
| 2.5 MS/s | Firmware, 2.1 MHz | −1 dB | −44 dB | −40 dB |
| | Auto, 2.3 MHz | 0 dB | −40 dB | −43 dB |

About −40 dB and less is the limit of this measurement. Everything below the span shows up inside it at that level. In the app at 10 MS/s, the image of 88.2 MHz fell from −62 to −90 dB with 9.2 MHz.

**In ImSDR:** Auto is on by default, and is a compromise between images and a weak lower end of the span. At 12 and 10 MS/s, 10.8 and 9.2 MHz keep images out better, but made too much of the span unusable: 1.2 and 0.8 MHz are weaker by more than 3 dB, instead of 0.9 and 0.6 MHz. At 6 MS/s, the next narrower filter has 4.1 MHz and would cut off a third of the span. So strong stations up to about 0.3 MHz below the span can leave an image, and a narrower filter, set by hand, weakens it.

### The filter with decimation

Decimation keeps only a part of the span. The filter always lets through what is above that part, so the closer it is to the upper edge, the narrower the filter can be. The limit is the tuner's own image: its mixer folds what lies above the oscillator back into the span, at the same distance below it. This is how much weaker 88.2 MHz was as such an image than when it was really there, at 10 MS/s:

| Distance from the edge, MHz | 0.2 | 0.3 | 0.4 | 0.5 | 0.6 | 0.7 | 0.8 | 0.9 | 1.2 | 1.5 | 6 |
|---|---|---|---|---|---|---|---|---|---|---|---|
| Weaker by, dB | 13 | 21 | 29 | 38 | 49 | 64 | 60 | 62 | 61 | 61 | 58 |

- From 0.7 MHz on it is about 60 dB, as good as further away. A DAB channel at 222 MHz was at least 50 dB weaker from 0.6 MHz on, and a DVB-T channel at 642 MHz at least 37 dB: it wasn't strong enough to show more.
- The high-pass filter weakens a station by 14 dB at 0.4 MHz from the edge, by 4 dB at 0.5, and not at all from 0.6 MHz on.
- A station at 0.9 to 2.2 MHz from the edge appeared again at twice that distance, but 59 to 63 dB weaker.

**In ImSDR:** what is kept ends 0.9 MHz below the upper edge. With 1 MHz, 12 MS/s with 4× and 6 MS/s with 2× would need a filter between 4.1 and 5.8 MHz. So the device is tuned lower than the centre that is shown, and the software shifts the kept part back. By how much, and the width that Auto takes, the narrowest one that reaches 0.1 MHz further down than what is kept, both in MHz:

| Rate | 1× | 2× | 4× | 8× | 16× |
|---|---|---|---|---|---|
| 12 MS/s | 0, 11.1 | 2.1, 7.1 | 3.6, 4.1 | 4.35, 2.5 | 4.725, 2.1 |
| 10 MS/s | 0, 9.4 | 1.6, 6.1 | 2.85, 3.5 | 3.475, 2.3 | 3.788, 2.1 |
| 6 MS/s | 0, 5.8 | 0.6, 4.1 | 1.35, 2.5 | 1.725, 2.1 | 1.913, 2.1 |
| 2.5 MS/s | 0, 2.3 | 0, 2.1 | 0.038, 2.1 | 0.194, 2.1 | 0.272, 2.1 |

What it gains depends on where the strong stations are. The noise floor at 10 MS/s, in dBFS of the converter in 5 kHz, compared with keeping the middle of the span and the filter that this needs. In brackets, the highest value at the converter, which clips at 0.66:

| Sensitive | 85.5 MHz, 4×: middle | Tuned lower | 100.2 MHz, 4×: middle | Tuned lower | 94.5 MHz, 2×: middle | Tuned lower |
|---|---|---|---|---|---|---|
| 8 | −92.6 (0.35) | −93.1 (0.01) | −93.9 (0.07) | −94.3 (0.03) | −93.3 (0.16) | −93.5 (0.14) |
| 10 | −78.1 (0.65) | **−88.3** (0.01) | −88.0 (0.18) | −89.0 (0.08) | −86.3 (0.47) | −87.0 (0.35) |
| 11 | −73.7 (0.66) | **−84.2** (0.02) | −83.1 (0.30) | −84.1 (0.12) | −79.3 (0.65) | −80.2 (0.56) |
| 12 | −67.2 (0.66) | −66.6 (0.21) | −73.5 (0.42) | −75.8 (0.18) | −67.7 (0.65) | −70.4 (0.65) |

- **With a strong station above what is kept,** here 88.2 MHz, 1.45 MHz above it, the floor is 10 dB lower, until the station overloads the stages in front of the filter too: from level 12 on, or 13 on another day.
- **With the strong stations inside what is kept,** no filter can help, and it is at most 3 dB.
- **With one up to about 0.5 MHz above what is kept,** nothing is gained either: it is still far enough below the upper edge to pass both filters. It helps to move the centre so that the station is further away.
- The carrier of a station was at the same place at every rate and decimation, within 110 Hz. The tuner's steps and the programme make as much.

### Setting the filter

libairspy has no call for the filter, but `airspy_r820t_write()` writes any register of the tuner. For a step from 0 to 63:

| Register | Value | Notes |
|---|---|---|
| 10 | `0xB0 \| (15 − step % 16)` | The firmware's comment: "Optimal. Don't touch!" |
| 11 | `0x0F \| {0xE0, 0x80, 0x60, 0x00}[step / 16]` | The lower four bits are the high-pass filter |

- **Every start brings back the firmware's filter.** Gains and frequency survive a start, the filter doesn't. During a run it stays, also while tuning and changing gains.
- The two writes take 3.4 to 3.8 ms and don't interrupt the samples: with ten changes per second, nothing was lost.

**In ImSDR:** `AirspyFilterRegisters()` calculates the values, and `AirspySession::StartDevice()` writes them right after each start. What was received before that is within the first transfer, which is thrown away. At 12 MS/s that is close: 3.8 of 4.1 ms.

## Gain

### Three stages and two presets

- The tuner has an LNA (0 to 14), a mixer (0 to 15) and a VGA (0 to 15). The numbers are steps, not dB.
- The presets "linearity" and "sensitivity" are only tables in libairspy, with 22 levels each. The device doesn't know them.
- The LNA and the mixer can set themselves. The tuner does that alone, and libairspy has no call that tells which gain it chose.

**In ImSDR:** Sensitive, Linear and Manual. The tables are copied, so that Manual can begin with the values of the preset. A stage that sets itself reads "auto".

### Hidden clipping

Something behind the VGA clips long before the converter is full: at about ±1360 of its 2047 steps, which is **−3.6 dB of full scale**, and up to −2.7 dB at the highest gains. With the LNA and the mixer at a fixed gain and a strong signal:

| VGA | 0 | 1 | 2 | 3 | 4 | 5 | 6 to 15 |
|---|---|---|---|---|---|---|---|
| Highest value | 435 | 641 | 949 | 1324 | 1345 | 1357 | 1360 to 1370 |

- A meter up to full scale never gets there, so nothing seems to clip. At Sensitive 14, 39 % of the samples were at that limit.
- Strong stations overload the tuner even earlier. The noise floor then rises by 20 dB or more, and false signals appear. No filter in software removes those.

**In ImSDR:** the ADC meter ends at −3.6 dB, and its mark is 10 dB below that. The default is Sensitive 10. With a very strong station in the span even that can be too much: here, 88.2 MHz needs 8.

## From real samples to IQ

libairspy can do it, but its filter is short, so that mirror images remain near the edges of the span:

| Station, from the centre, at 10 MS/s | Image with libairspy | With a filter of 127 taps |
|---|---|---|
| +0.7 MHz | −66 dB | −81 dB |
| −4.3 MHz | −54 dB | −70 dB |
| +4.5 MHz | **−28 dB** | −83 dB |

The last column is mostly the limit of the measurement: the images may be weaker than that.

**In ImSDR:** `dsp::RealToIqConverter12Bit` does it, with no images above −78 dB in the inner 95 % of the span. The result has **half the amplitude**. The filter makes peaks of a clipped signal that are higher than the signal was, and limiting them in I but not in Q gave every strong station a mirror image. So everything from the Airspy reads 6 dB lower than its converter's level.

A full-span recording contains this IQ as ci16, not the real samples.

## Which image is which

A signal that moves by twice the step when the centre is moved is an image. Its place tells the cause. For a station f and a centre C:

| It appears at | Cause | What helps |
|---|---|---|
| 2 · (C − rate / 2) − f | Folded in from below the span, by the converter | A narrower filter, or a centre with the station inside the span |
| 2 · C − f | The conversion to IQ | Fixed in ImSDR. libairspy's has it near the edges |
| 2 · (C + rate / 2) − f | The tuner's own image, on the other side of its oscillator | About 60 dB down from 0.7 MHz below the upper edge on, but [strong closer to it](#the-filter-with-decimation) |
| Elsewhere, and goes away with less gain | Overload | Less gain |

C and the rate are those of the device. With decimation, it is [tuned lower](#the-filter-with-decimation) than the centre that ImSDR shows.

## Tuning

- **Range:** officially 24 to 1750 MHz, and only 1700 on the product page. At 10 MS/s this tuner reported a lock up to 1825 MHz and lost it from 1830.
  **In ImSDR:** 26.7 to 1800 MHz for the centre. Signals above 1750 MHz weren't checked on air.
- **Retuning during a run** takes 3 ms. With the released firmware, it loses samples, and nobody says so: about 150 of IQ at 12 MS/s for a step of 1 MHz, and 2400 from 140 to 96 MHz. At 2.5 MS/s it loses none. Changing the gain preset takes 15 ms, and loses nothing. Neither says which sample is the first with the new setting.
  **In ImSDR:** the first block that arrives after the change gets the new frequency. Up to one transfer may be marked wrongly: 4.1 ms at 12 MS/s, 20 ms at 2.5 MS/s.
- **Steps:** the tuner rounds the frequency to steps of 12 Hz at 100 MHz, and up to 190 Hz above 885 MHz (source). So it can be off by half of that, up to 95 Hz.
  **In ImSDR:** ignored. An error of the clock of 0.1 ppm makes as much.
- **Clock:** the device has no rates in between, so the rate can't be corrected for its clock.
  **In ImSDR:** PPM corrects only the frequency.

### Lowest frequency

The tuner's oscillator is specified in the firmware for 1.77 to 3.9 GHz, divided by at most 64, so it reaches down to 27.66 MHz (source). It has to be above the centre by half the span. That gives another limit at each rate:

| Rate | Lowest centre |
|---|---|
| 12 MS/s | 21.7 MHz |
| 10 MS/s | 22.7 MHz |
| 6 MS/s | **24.7 MHz** |
| 2.5 MS/s | **26.4 MHz** |

Below that, the released firmware sets the oscillator outside of its range, and it may or may not lock. The unreleased one stays on the old frequency. Neither reports an error.

This device locked down to an oscillator of 26.75 MHz, and not at 26.5. So at 2.5 MS/s it doesn't lock below a centre of 25.5 MHz, and at 6 MS/s it still does at 24. Bit 6 of the tuner's register 2 tells whether it is locked: `airspy_r820t_read()`.

**In ImSDR:** the centre can be tuned from 26.7 MHz on, at every rate and decimation. With decimation, the device is [tuned lower](#the-filter-with-decimation) than that, and its oscillator is nearer to the centre: at 2.5 MS/s with 16×, it is only 0.98 MHz above it, at 27.68 MHz. At a centre of 26.7 MHz, this device locked at every rate and decimation.

## Starting and stopping

### The first transfer

- The first samples arrive 20 to 40 ms after the start.
- They begin with up to 5 ms of silence, until the tuner delivers a signal. With USB packing, up to half a millisecond of garbage near full scale may come before that, but not at every start.

**In ImSDR:** the first transfer of every run is thrown away.

### When the stream breaks

If one USB transfer fails or is incomplete, libairspy stops the stream without a word: the callback just isn't called any more (source).

**In ImSDR:** the session asks `airspy_is_streaming()` regularly, and ends the run with "The Airspy was unplugged" or "The Airspy has stopped sending samples".

## Lost samples

- **On the PC:** libairspy takes the samples from USB in one thread and hands them over in another, with a queue of 8 transfers between them. If that is full, it says how many samples were lost.
  **In ImSDR:** the sample count goes on by as many, so everyone sees a gap of the true length. It isn't counted as Dropped yet.
- **In the device or on USB: nobody says so.** The firmware counts such errors only in debug builds (source). At 12 MS/s without packing, 7 % were missing while libairspy reported none.
  **Not reported in ImSDR.** The signs are a sample rate that is too low, and a [pattern](#lines-of-its-own) that is suddenly at another place. The spur suppression notices the second and learns the pattern afresh, but it can't tell how many samples are missing.

### Bursts of garbage

On one day, bursts of about 8000 samples arrived as values near full scale, at 12, 10 and 6 MS/s: 2 to 6 of them in 13 to 19 s. libairspy reported nothing. After the Airspy was moved to another USB port, there were none in 102 s at 10 MS/s and 67 s at 12.

- **Probable cause:** interference on the USB cable, which ran close to the computer in the first place. It wasn't tried again there.
- **An explanation that fits (source):** the device has only 32 KiB for its samples, which is 0.7 ms at 12 MS/s. It packs them in the same memory, block by block with 4096 samples each. If USB is held up for longer than that, new samples overwrite those that are waiting, and packed and unpacked ones get mixed. Two blocks are about 8000 samples. Without packing there was no garbage, but the signal jumped in a few places.

**In ImSDR:** nothing. If bursts appear, move the cable away from the computer, or try another port.

## Lines of its own

Lines that stay at the same distance from the centre, whatever the Airspy is tuned to, come from the device. They are there with a terminator, at any gain, and with or without packing. These are the strongest in the inner 95 % of the span, in dBFS as ImSDR shows them. At the lowest gain, the noise is at −119 dBFS in 122 Hz at 12 MS/s:

| Rate | State | Strongest lines, from the centre | Strongest with ImSDR's suppression |
|---|---|---|---|
| 12 MS/s | A | 0: −72. −2 and +2 MHz: −73 | −100 to −105 |
| | B | +2 MHz: −67 to −68. −2 MHz: −78. 0: −91 to −93 | −97 to −101 |
| 10 MS/s | | 0: −92 or less | −101 to −107 |
| 6 MS/s | Noisy | −1 MHz: −69 to −70 | −88 to −91 |
| | Quiet | −1 MHz: −70 to −72 | −98 to −101 |
| 2.5 MS/s | | +1.246 MHz, at the edge: −80. About 30 others, at most −84 | Not suppressed |

The released firmware and a development build, `devel` d26c6aa, have the same lines and the same states.

### Where they come from

At 12, 10 and 6 MS/s, something in the device adds a small pattern to the converter's samples, of up to 4 of its steps. It has several parts:

| Part | Repeats every | Lines at 12 MS/s | Cause |
|---|---|---|---|
| The processor's clock of 20 MHz | 6 real samples | −2 and +2 MHz | Its harmonics are folded into the span, as the converter takes 24 million samples per second |
| A quarter of the converter's rate | 4 | The centre | Not known |
| The tuner's clock of 25 MHz | 24 | The other whole MHz, at most −88 dBFS | Like the processor's clock, we assume |
| Sending a block over USB | 4096 | Beside the strong ones, 5.86 kHz apart, −86 to −103 dBFS | The converter reads up to 0.6 steps lower while the device sends |

- **It repeats exactly.** All clocks come from one crystal, so the parts together repeat every 12,288 real samples, at each of the three rates. At 10 MS/s the first three repeat every 4 samples, so all their lines fall on the centre and the edges, which is why this rate looks so much cleaner. At 6 MS/s they repeat every 12.
- **It doesn't depend on** the gain or the frequency, from 30 to 1700 MHz.
- **Each start is different.** The pattern is shifted, and the converter's clock gets into one of two states whenever the rate is set. At 12 MS/s, these are A and B in the table above. At 6 MS/s, one of them has 7 dB more noise at the lowest gain. Nothing tells which state it is, and no setting chooses it.
- **It drifts a little:** by up to 0.3 dB and 1.3° in 10 s.
- **The dip while sending** is there with and without packing. It lasts as long as a block takes over USB, 130 µs packed and 370 µs not packed, whatever the rate. Without packing, a block has 8192 samples, so the lines are half as far apart.

What isn't part of the pattern:
- A few weak lines 5.5 to 5.7 MHz above the centre at 12 MS/s, and 2.6 to 2.8 MHz above it at 6. They are the strongest that the suppression leaves. Their cause isn't known.
- Harmonics of the crystal that the tuner receives, such as at 100 MHz. They are real signals, and move with the tuning.
- The lines at 2.5 MS/s, which are of another kind.

**The converter's clock seems to wobble** at 12 MS/s, also with a period of 6 samples. That would give each strong station images 4 MHz beside it, by an estimate from the noise about 62 dB weaker than the station. They depend on the signal, so subtracting can't remove them. We haven't seen them on a real station yet.

**In ImSDR:** `dsp::PatternSuppressor` learns the pattern while receiving and subtracts it, as [architecture.md](architecture.md#spur-suppression) describes. How it came to that is in [the postmortem](airspy-spurs-postmortem.md). It is on by default at 12, 10 and 6 MS/s, and the row Spurs behind the cog switches it off. The lines are there for the first 4 ms of a run, or 8 at 6 MS/s, and after a loss that nobody reported, for two to five windows, which is 8 to 20 ms at 12 MS/s, and usually 80 ms at 6 MS/s in the noisy state. With much gain a loss may not be noticed, but then the noise hides most of the lines.

**While tuning** at 12 MS/s with the released firmware, each retune loses samples, so the lines flicker: they are there for 2 to 3 % of the time with 10 retunes per second, 8 to 13 % with 30, 22 to 28 % with 60 and 46 to 55 % with 160. In the waterfall, that shows as single dots. They are gone at most 0.1 s after the tuning ends. At 10 and 6 MS/s, and with the development build, nothing flickers. At 12 MS/s it makes no difference to the CPU load that could be measured.

## The rest of the hardware

### Bias-T

It puts 4.5 V on the antenna port. The device keeps it on when the run ends, and also when the program does.

**In ImSDR:** off at first, never stored, and switched off after every run, however that ended.

### External clock

The device takes 10 MHz at its clock input, but looks for it only when it is powered up (source). libairspy can't tell whether it is in use.

**In ImSDR:** no row for it, unlike with the HackRF.

### Linux

- The kernel has a driver of its own for the Airspy (`airspy`, `/dev/swradio0`), which takes the device when it is plugged in. With it, only 7 of 21 starts delivered samples. libairspy detaches it when it opens the device, and then 30 of 30 worked, so it needs no blacklisting.
- Without the right to open the device, libairspy lists it without a serial number. The rules for that come with Ubuntu's package.

**In ImSDR:** only libairspy is used, and a device without a serial number isn't listed.

### The Airspy Mini

It has the same USB ID and the same firmware project, but other tables (source): 6 and 3 MS/s are listed, 10 and 4.096 hidden.

**Not handled in ImSDR:** a Mini isn't supported, but would be listed as "Airspy R2". By the source, it would work at 6 MS/s and refuse 12, 10 and 2.5. The version text begins with "AirSpy MINI" instead of "AirSpy NOS", so it could be told apart.

## Still open

- Whether signals between 1750 and 1800 MHz appear at the right frequency
- A long run at 12 MS/s, and the other [checks by hand](features.md#checks-by-hand)
- Noticing samples that get lost in the device, for example by comparing the number of samples with the clock
- Whether strong stations have images 4 MHz beside them at 12 MS/s, from the [wobble of the converter's clock](#where-they-come-from)

## Trying it out

`imsdr_airspy_tool` receives through ImSDR's own source, and reports the speed and every loss that libairspy knows of. It never switches on the Bias-T. For example, 20 s at 12 MS/s without decimation or retuning, at 96.6 MHz, Sensitive 10 and with the filter at 11.1 MHz:

```sh
imsdr_airspy_tool 20 12e6 1 0 96.6e6 10 11.1e6
```

Two more arguments write the first second to a file, as cf32, and switch off the suppression of the [lines](#lines-of-its-own):

```sh
imsdr_airspy_tool 3 12e6 1 0 300e6 0 0 lines.cf32 0
```
