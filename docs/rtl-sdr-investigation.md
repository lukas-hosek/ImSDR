# The RTL-SDR: how it behaves

What we found out about the RTL-SDR and librtlsdr before building ImSDR's support for it. How ImSDR will use it is in [rtlsdr-architecture.md](rtlsdr-architecture.md).

**What this is based on**
- **One stick, an RTL-SDR Blog V3.** It has an RTL2832U (converter and USB), an R820T2 tuner, which the library calls "R820T", and a 28.8 MHz crystal. HF goes past the tuner into the Q input of the converter. Other sticks may behave differently, above all the V4 and V4L: see [Other sticks](#other-sticks).
- librtlsdr 2.0.1 from Ubuntu (2.0.1-2build1), Linux 7.0 and a USB 2.0 port. Measured in December 2026.
- A 100 MHz dipole without an amplifier. Lost samples, the PLL's limits, the noise curves of the filters and the times of the calls don't depend on it.
- What is marked **(source)** was only read in librtlsdr's code, and not tried.

Offsets are from the centre of the span, and levels are relative to full scale (dBFS) unless something else is said.

## Overview

| Quirk | Planned for ImSDR |
|---|---|
| [3.2 MS/s works, but shows no more than 2.88](#usable-span) | Offered all the same |
| [The lower rates let in more from outside than decimating on the PC](#usable-span) | Offered from 0.96 MS/s |
| [The chip never reports lost samples, but the clock shows them](#finding-losses) | Found by the clock |
| [Gaps at the start and the end of each run](#rates-and-lost-samples) | Thrown away |
| [The tuner's filter can't be narrower than 2.1 MHz](#the-tuners-filter) | Keys for 2.1 and 2.8 MHz |
| [Below 25.85 to 26.2 MHz the tuner receives 64 times the frequency, and reports success](#frequencies-and-the-pll) | Direct sampling below 26.5 MHz |
| [HF needs the digital AGC](#hf-direct-sampling) | Switched on there |
| [HF folds at 14.4 MHz](#hf-direct-sampling) | Can't be helped. The window says so |
| [The automatic gain clips near strong stations](#gain) | Not offered |
| [A small DC spike, but no mirror images](#dc-and-mirror-images) | A DC block, no IQ balancer |
| [A new frequency arrives before its call returns](#times) | Each block gets the frequency it was received with |
| [The first call after a pause fails, and others hide errors](#traps-in-librtlsdr) | A harmless call goes first |
| [The Bias-T stays on after the program ends](#traps-in-librtlsdr) | Switched off after every run |
| [Serial numbers are all the same](#traps-in-librtlsdr) | Equal ones are counted |

## Rates and lost samples

The chip takes 225,001 to 300,000 and 900,001 to 3,200,000 S/s. The samples are 8-bit unsigned I and Q.

Four independent checks found no lost samples:

| Check | Rate | Length | Result |
|---|---|---|---|
| The chip's test counter | 12 rates from 0.25 to 3.2 MS/s | 9 s each | At most one gap of up to 312 bytes per run, at its start |
| Counter, and the data rate against the PC's clock | 2.4 MS/s | 30 s | Nothing after the start |
| The same | 3.2 MS/s | 150 s | Nothing after the start |
| The same, while compiling on 32 cores | 3.2 MS/s | 38 s and 14 s | Nothing |
| The same, while compiling on 32 cores | 2.4 MS/s | 14 s | Nothing |
| Data rate alone, with a real signal | 3.2 MS/s | 90 s | Nothing. Steps of at most 13 samples, which is the accuracy |
| Phase of the 19 kHz pilot of FM stations | 3.2 MS/s | 59 s | No step. 64 samples cut out on purpose were found |
| The same, three stations | 2.4 MS/s | 14 s | No step |

- The counter has 8 bits, so it doesn't see a loss of a multiple of 256 bytes. That is why the other checks were needed.
- **At the start** of a run there can be gaps within the first 100,000 bytes. **At the end**, transfers that arrive after `rtlsdr_cancel_async()` have gaps too, in the last 10 ms.
- The clock ran 1.9 to 2.9 ppm off the PC's.
- Not tested: a USB hub, a slower PC, another stick.

### Finding losses
The chip never says that samples were lost. The PC's clock does: delays on the way only make the data later, so the earliest arrival in a window of time is steady to a few microseconds, and a loss moves it for good. A prototype with windows of 0.25 s, which reports a loss once three windows in a row are more than 1 ms late, had its receiving thread stopped on purpose, with 64 transfers of 32 KiB waiting:

| Rate | Stopped for | Reported | Against the counter |
|---|---|---|---|
| 2.4 MS/s | 100 ms | Nothing, correctly: the transfers cover 437 ms | |
| 2.4 MS/s | 500 ms | 69.3 ms lost | 5 samples off |
| 2.4 MS/s | 1000 ms | 569.3 ms lost | 8 samples off |
| 2.88 MS/s | 300 ms | Nothing, correctly: the transfers cover 364 ms | |
| 2.88 MS/s | 450 ms | 91.1 ms lost | 6 samples off |
| 2.88 MS/s | 1500 ms | 1141.5 ms lost | 1 sample off |

There was no false alarm in 38 s at 3.2 MS/s with a busy PC. The report comes about 0.75 s after the loss.

## Usable span

Two filters shape the span: the chip's own digital one, which depends on the rate, and the tuner's in front of it. A station moved through the span and over its edge, at 88.2 MHz with nothing else near it, gave these levels relative to the centre:

| Rate | Tuner's filter | Weakened inside the span | How a station outside the span shows up inside |
|---|---|---|---|
| 2.4 MS/s | 2.8 MHz | ±0.91: −1 to −2 dB. ±1.01: −2 to −3. ±1.08: −3 to −5 | At ±1.08: −17 to −20 dB. ±1.01: −23 to −34. ±0.91: −39 or less |
| 2.4 MS/s | 2.1 MHz | ±0.91: −2 to −3. ±1.01: −7 to −11. ±1.08: −12 to −21 | −46 dB or less everywhere |
| 2.56 MS/s | 2.8 MHz | ±0.97: −1 to −2. ±1.08: −3 to −4. ±1.15: −5 to −6 | At ±1.15: −20 to −32. ±1.08: −31 or less |
| 2.88 MS/s | 2.8 MHz | ±1.09: −2 to −3. ±1.21: −4 to −5. ±1.30: −7 to −9 | At +1.30: −22. ±1.21: −30 or less |
| 2.88 MS/s | 2.1 MHz | ±1.09: −11 to −22. ±1.21: −24 to −42 | −41 dB or less |
| 3.2 MS/s | 2.8 MHz | ±1.22: −4 to −6. ±1.34: −10 to −15. ±1.44: −16 to −29 | Beyond ±1.3: −22 to −25. ±1.22: −34 or less |
| 3.2 MS/s | 2.1 MHz | ±1.22: −25 to −34 | −39 dB or less |
| 3.2 MS/s | 6 MHz, the library's choice | ±1.22: −5. ±1.34: −10. ±1.44: −15 | At ±1.22 to ±1.44: −17 to −20 |
| 1.92 MS/s | 2.4 MHz | ±0.81: −1 to −2. ±0.86: −3 to −4 | At ±0.86: −12 to −14. ±0.73: −36 or less |
| 1.92 MS/s | 2.8 MHz | ±0.81: −2. ±0.86: −3 to −4 | At ±0.86: −13 to −14. ±0.81: −19 to −20. ±0.73: −33 or less |
| 1.6 MS/s | 2.8 MHz | ±0.67: −2. ±0.72: −3 | At ±0.72: −13. ±0.67: −18 to −19. ±0.61 and further in: −31 or less |
| 1.6 MS/s | 2.1 MHz | ±0.67: −1. ±0.72: −2 to −3 | At ±0.72: −12 to −13. ±0.67: −20. ±0.61: −34 or less. ±0.48: −42 or less |
| 1.44 MS/s | Both | ±0.60: −1 to −2. ±0.65: −2 to −3 | At ±0.65: −11 to −13. ±0.60: −16 to −18. ±0.55 and further in: −31 or less |
| 1.2 MS/s | Both | ±0.50: −1 to −2. ±0.54: −3 | At ±0.54: −12. ±0.50: −17 to −18. ±0.46 and further in: −29 or less |
| 0.96 MS/s | Both | ±0.40: −1 to −2. ±0.43: −3 | At ±0.43: −12. ±0.40: −17 to −18. ±0.36 and further in: −28 or less |

- **3.2 MS/s shows no more than 2.88:** the chip's digital filter cuts off at about ±1.25 MHz at both.
- **The lower rates are worse than decimating 2.4 MS/s on the PC:** the chip's filter is soft, so a station just outside comes in at −12 dB, and the samples still have only 8 bits.
- 2.4 and 2.88 MS/s are whole fractions of the crystal, 28.8 MHz / 12 and / 10.

The chip's digital filter by itself, from noise, at a share of the rate from the centre. Noise from outside the span is in it too, so the outermost values are too high:

| Rate | ±0.35 | ±0.40 | ±0.44 | ±0.48 |
|---|---|---|---|---|
| 3.2 MS/s | −1.3 dB | −4.0 | −7.2 | −10.2 |
| 2.88 MS/s | −0.8 | −2.6 | −4.7 | −7.2 |
| 2.4 MS/s | −0.5 | −1.8 | −3.7 | −5.6 |
| 1.92 MS/s | −0.2 | −1.3 | −2.7 | −4.2 |
| 0.25 to 1.6 MS/s | 0 | −0.4 to −1.1 | −1.5 to −2.5 | −2.3 to −3.5 |

## The tuner's filter

`rtlsdr_set_tuner_bandwidth()` takes any width and uses the next one that it has. What the tuner really lets through, by the 88.2 MHz station relative to the 6 MHz filter:

| Asked for | Passes, within 6 dB | Real width |
|---|---|---|
| 350 kHz | −0.4 to beyond +1.4 MHz | At least 1.8 MHz |
| 550 kHz | −0.4 to beyond +1.4 | At least 1.8 |
| 900 kHz | −0.65 to +1.4 | 2.05 |
| 1.2 MHz | −0.8 to +1.25 | 2.05 |
| 1.45 MHz | −0.9 to +1.1 | 2.0 |
| 1.7 MHz | −1.05 to +1.0 | 2.1 |
| 2.05 MHz | −1.35 to +1.15 | 2.5 |
| 2.43 MHz | Beyond −1.4 to +1.4 | At least 2.8 |
| More | The whole span | 6 or more |

- **Up to 1.7 MHz it is always the same filter,** from about 0.5 to 2.55 MHz of the tuner's intermediate frequency. The library only moves that frequency, so a "narrower" filter just lies off the centre. 1.7 MHz is the one in the middle.
- So there are three useful widths, 2.1, 2.8 and 6 MHz. A strong station within ±1 MHz always reaches the converter.
- Without a width, the library takes the rate: 2.8 MHz at 2.4 MS/s, but 6 MHz at 2.88 and 3.2. There, 2.43 MHz has to be asked for.
- The width also sets the intermediate frequency: 1.815 MHz with 2.43 MHz, 1.45 MHz with 1.7 MHz, 3.57 MHz with 6 MHz.
- Noise alone is not enough to measure this. At full gain without a signal it is smaller than one step of the 8-bit samples, unless the digital AGC is on.

## Frequencies and the PLL

With the 2.43 MHz filter:

| Centre frequency | What happens |
|---|---|
| Up to 11.5 MHz | "PLL not locked!" on stderr. The call still returns success |
| 11.6 to 25.84 MHz | The PLL locks, but the tuner receives 64 times the frequency |
| 25.86 to 1768.0 MHz | Works |
| From 1768.2 MHz | "No valid PLL values", and the call fails with −1 |

- **Below 25.84 MHz the library runs out of dividers.** It needs an oscillator of at least 1770 MHz and divides it by up to 64, for the frequency plus the intermediate one. Below 1770 / 64 − 1.815 = 25.841 MHz it goes on with a factor of 128, but leaves the tuner's divider at 2.
- That was checked with eight frequencies from 12.71 to 13.15 MHz: the spectrum there was that of 928 to 956 MHz (correlation 0.70 to 0.95).
- So there is noise and nothing else at 24 MHz, although the tuner is said to begin there. The limit moves with the intermediate frequency. With the 1.7 MHz filter it is 26.206 MHz by the same formula: there was no reception at 26.20 MHz, and full reception at 26.22. With the 6 MHz filter it would be 24.09 MHz, which wasn't measured.
- The upper limit is also 1770 MHz minus the intermediate frequency.
- The PLL's steps leave the frequency off by up to about ±220 Hz at 1.3 GHz and ±27 Hz at 144 MHz (source).

## HF: direct sampling

`rtlsdr_set_direct_sampling(dev, 2)` puts the antenna past the tuner straight on the converter, which runs at 28.8 MS/s.

- **It needs the digital AGC,** `rtlsdr_set_agc_mode(dev, 1)`. Without it, only two values of the 256 were used at 6 to 27 MHz. With it, there were 27 to 256.
- The AGC is calm: the level changed by at most 0.7 dB within 10 ms. After the start at 700 kHz it rose by 6 dB in 0.8 s.
- Real stations came in, even on the FM dipole: 909, 1179, 1188 and 1260 kHz, and 7320 kHz at 48 dB above the noise. The frequencies were right. Between 31 and 47 % of the lines from 0.7 to 9.6 MHz stood on the grid of the broadcast bands (21 % at 3.7 MHz), where 2 to 4 % would be chance.
- **It folds at 14.4 MHz,** half of 28.8. 7320 kHz showed up at 21,480 as strongly as at its own place, and 909, 1188 and 1260 kHz at 27,891, 27,612 and 27,540. Above 14.4 MHz, nothing tells a station from the mirror image of another.
- There is no gain and no filter: the whole range from 0 to 28.8 MHz reaches the converter.
- Switching it off resets the tuner, so gain and filter have to be set again.
- The I input (`1`) has no antenna on a V3.

## Gain

The R820T has 29 steps, in dB: 0, 0.9, 1.4, 2.7, 3.7, 7.7, 8.7, 12.5, 14.4, 15.7, 16.6, 19.7, 20.7, 22.9, 25.4, 28.0, 29.7, 32.8, 33.8, 36.4, 37.2, 38.6, 40.2, 42.1, 43.4, 43.9, 44.5, 48.0, 49.6.

- **The tuner's automatic gain clips near strong stations.** On the dipole, 36 to 56 % of the samples were at the limits at five places of the FM band. Away from it, it behaved: −18 dBFS at 118 MHz and −23 at 433 MHz. The library adds 10 dB in the last stage while it is on (source).
- On the dipole, 88.2 MHz clipped at 29.7 dB, and later, when it arrived stronger, at 20.7 dB. The other stations didn't clip at 20.7 dB.
- At 20.7 dB and where nothing strong is received, such as 118 and 433 MHz, the noise is smaller than one step of the samples. Weak signals there need more gain.
- After switching between automatic and fixed gain, every fixed step gave the same level again within 0.3 dB.

## DC and mirror images

- I and Q are off by about −0.10 of a step at every fixed gain. That makes a line at −61 dBFS in the centre, 16 to 20 dB above the noise with 4096 bins. With the digital AGC it was −0.68 steps.
- **There is no mirror image.** I and Q are made digitally, from the samples of one converter, so they can't differ in gain or phase. To see below the noise, the signal was correlated with what is at the mirrored place. An image of −50 dB, added as a control, was found as −50.0 dB:

  | Signal | Mirror image |
  |---|---|
  | 95.7 and 94.6 MHz, 7 s at 2.4 MS/s | None down to −98 dB |
  | 96.2 MHz, the same | None down to −88 dB |
  | 7320 kHz with direct sampling, 5 s at each of three centres | None down to −61 dB, where the noise is the limit |

  For comparison, the HackRF's images are 48 to 57 dB below their signals, and 59 to 72 dB with the balancer.

## Times

| Call | Takes |
|---|---|
| Open, close | 754 ms, 243 ms |
| List the devices | 30 ms |
| Tune | 96 ms, always to within 1 ms |
| Gain | 46 ms |
| Tuner's bandwidth | 149 ms |
| Digital AGC | 9 ms |
| Stop receiving | 44 ms |
| Direct sampling on, off | About 210 ms, 570 ms |

- **A new frequency** is in the samples 60 ms after the call begins, and has settled after 68 ms, but the call returns only after 95. That was the same with transfers of 16 and 256 KiB.
- Transfers of 32 KiB arrive every 6.8 ms at 2.4 MS/s.

## Traps in librtlsdr

- **The first call after a pause fails.** After 300 ms or more without a control call, the next one fails with −9 (EPIPE) in most cases, whether the stick receives or not, and works when it is repeated. After 200 ms or less it never failed.
- `rtlsdr_set_testmode()` and `rtlsdr_set_agc_mode()` write to the same register, so the first one also switches the digital AGC off.
- **Many functions hide errors.** `rtlsdr_set_center_freq()` returns 0 although the PLL hasn't locked, and `rtlsdr_reset_buffer()` always returns 0. `rtlsdr_set_bias_tee()` does too, and if its read fails as the first call after a pause, it writes an undefined value to the chip's pins.
- `rtlsdr_read_async()` blocks until it is cancelled, so it needs a thread. `rtlsdr_cancel_async()` returns −2 if it isn't running yet.
- The Bias-T stays on after the device is closed. On the V3 it is 4.5 V on GPIO 0.
- Opening the stick takes it from the kernel's DVB-T driver, and closing gives it back. No blacklisting is needed.
- The V3's USB strings are Realtek's own, "Realtek / RTL2838UHIDIR", with the serial number 00000001. So neither tells a V3 from an unbranded stick, or two sticks from each other.

## Other sticks

Nothing in this section was measured, as there was no other stick to try.

- **RTL-SDR Blog V4:** an R828D tuner with three inputs, and an upconverter for HF in place of direct sampling. From the source of librtlsdr 2.0.1:
  - It is recognised by its USB strings, "RTLSDRBlog / Blog V4". They must not be changed.
  - Below 28.8 MHz the library adds 28.8 MHz by itself, and the program asks for the real frequency. So it must not switch to direct sampling, the PLL always has a valid divider there, and gain and filter work on HF too.
  - It switches between its inputs at 28.8 and 250 MHz, and the notch filters by frequency.
- **RTL-SDR Blog V4L ("Lite"):** an R828S tuner with two inputs, also with an upconverter ([datasheet](https://www.rtl-sdr.com/wp-content/uploads/2026/08/RTLSDR_V4L_Datasheet4.pdf), [announcement](https://www.rtl-sdr.com/rtl-sdr-blog-v4l-lite-now-available-for-purchase/)). librtlsdr 2.0.1 doesn't know it; Osmocom [added it later](https://github.com/osmocom/rtl-sdr/commit/0204c9cfb1c5ff7bd64f466ce5b8fe53b40a636a).
- **Other tuners** (E4000, FC0012, FC0013, FC2580): other gain steps, filters and frequencies. The library treats them as zero-IF, so they may well have a stronger DC spike and mirror images.

What to measure first on another stick: the lowest and highest frequency at which it really receives, not just locks. The widths of its filters. The usable span at 2.4 and 2.88 MS/s. HF. Whether the automatic gain clips. The time from a tuning call to the new frequency.

## Still open

- A hub, a slower PC, and a run of hours
- When a new frequency arrives with direct sampling: it was only measured with the tuner
- Whether weak signals come in right above 26.5 MHz: only noise and local interference were seen there
- HF with an antenna made for it, and how strong the mirror images are then
