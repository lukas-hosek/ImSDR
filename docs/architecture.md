# Architecture

The engineering side of the ImSDR design. It began with the notes on the [design canvas](https://claude.ai/artifact/2fVgqepxZ9UqzaCMDPEhWG), where UI layout and behaviour stay. Except for what is marked as "later", all of it is implemented. [interfaces.md](interfaces.md) has the interfaces between the modules.

## Modules

- **IQ sources**: HackRF, Airspy R2, RTL-SDR and the baseband player; other Airspys later. Exactly one is active, and its settings fill the SDR window.
- **Demodulators**: zero or more instances, added and removed at runtime. [Radio](#radio) (WFM, NFM, AM, USB, LSB, CW) and [MetOp AHRPT](#metop-ahrpt); LRPT, HRPT and LRIT/HRIT later. Each provides a window body, a settings popover, its band for the spectrum, a warning for its header and its row in the status bar's tooltip.
- **Baseband recorder**: records the full span, or a slice that is tuned like a demodulator.

Demodulators, the recorder and the source share one API: serialize and deserialize to JSON everything their UI can set, and propose a bookmark name. The same JSON restores the session, and a part of it makes a bookmark. Frequencies are stored next to it, by the engine.

A new demodulator gets the lowest number that no other one of its kind has, and keeps it while it is open.

## Two streams per source

Nothing outside a source sees anything but these two streams.

| | DSP stream | Record stream |
|---|---|---|
| Format | Always cf32, ±1.0 = ADC full scale | Native type, or cf32 |
| Content | Converted, decimated, and corrected as the user chose | Decimation off: the hardware bytes as received, or the IQ that was made of [real samples](#real-samples). Decimation on: the same buffer as the DSP stream |
| Used by | FFT and waterfall, demodulators, slice recording | Full-span recording |

A **run** lasts from one start of the source to its end. Sample rate, decimation and format are fixed within a run; changing one ends the run and begins another.

- Each block carries its RF centre frequency, a running sample count, and flags for dropped samples and a retune.
- Each run carries its sample rate, a format tag and an effective-bits hint (about 8 + ½·log2 D for an 8-bit source decimated by D). With the processing notes in the blocks (DC-blocked, mirrored), that is all the recorder needs to choose its format.

### Front-end

```
hardware buffer -> cf32, un-mirror -> DC block -> shift and decimation ÷D -> IQ balancer -> DSP stream
```

- [Decimation](#decimation) keeps the inner 90% of the new span free of folded signals, which are at least 78 dB down. A plain sum-and-shift rejects them by only about 13 dB.
- Decimation keeps the middle of the span, unless the source names another centre when the run begins. Then the decimation also moves that to 0 Hz, and the producer already gives its blocks the RF of that centre. The images that the IQ balancer looks for would no longer be mirrored around the centre then, so a source can't have both.
- The filters, also that of the IQ balancer, start afresh after a gap, a jump or a retune, so that no sample mixes the signals from before and after.
- The DC block follows the average with a time constant of 20 ms, so it only removes about 8 Hz on both sides of the centre.
- The DC block and the IQ balancer can be switched at any time. For the HackRF and the RTL-SDR the DC block is on at first, and everything else is off.
- With a converter whose LO is above the RF, the front-end swaps I and Q. This mirrors the spectrum and adds only a constant phase shift. Unlike flipping the sign of Q it is lossless in every integer format: `ci8` has −128 but no +128. Everything that reads the DSP stream gets an upright signal. The raw Record stream stays as received, and its blocks say that it is mirrored.
- Run the HackRF at 8 MS/s or more and decimate in software: its analog filters are poor at low rates.
- It runs on the CPU. If heavy DSP moves to the GPU, the whole front-end moves with it, so there is never a second conversion path.

### Real samples

Some receivers have only one analog-to-digital converter. It samples the tuner's intermediate frequency, at twice the rate of the span, and the tuner delivers that mirrored. `dsp::RealToIqConverter12Bit` makes ci16 IQ of it, before the samples get into a block:

- Multiplying by 1, i, −1, −i, ... shifts the spectrum by a quarter of the rate. This puts the centre at 0 Hz, and the signal comes out upright.
- A half-band filter then removes the other half of the spectrum, which is the mirror image, and every second sample is left out. After the shift every sample is either real or imaginary. So Q is only delayed, and I needs all of the filter's arithmetic.
- The filter calculates with 16-bit integers, twice as many at once as with floats. So it takes samples of 12 bits, and the smaller its coefficients are, the finer is their scale. Rounding the result to ci16 costs far more precision than the integers do, and a step of the Airspy's own converter is 16 of those of ci16.
- `RealToIqConverter12Bit` cuts its input into pieces that stay in the L1 cache, and each piece into 8 parts, one for each lane of a vector. `RealToIqFilter12Bit` then finds what it adds up in whole vectors, and works on four of them side by side, as the CPU would otherwise wait for every sum.
- The Airspy R2 sends its samples packed, with 12 bits each. `dsp::UnpackRealSamples()` unpacks a piece and measures its level in one pass, right before it is converted.
- The conversion leaves no images in the inner 95% of the span: they are 78 dB down or more. Towards the edges the filter ends, and there they appear. What the converter itself has folded into the span before, no filter can remove.
- A carrier at the full scale of the converter has the amplitude 0.5, so it reads 6 dB lower than one from a converter for IQ. This leaves room for a signal that clips: the filter makes peaks from it that are higher than the converter's range, and limiting I there, but not Q, would give every strong station a mirror image.

I and Q come from the same converter, so there is no imbalance between them, and no DC spike at the centre.

### Spur suppression

The Airspy R2 adds lines of its own to the spectrum, the strongest at 12 MS/s in the centre and 2 MHz beside it. At 12, 10 and 6 MS/s they come from a pattern that repeats exactly after 6144 samples of IQ, as all of its clocks come from one crystal. The pattern is another one after each start. `dsp::PatternSuppressor` learns it from the samples and subtracts it, right after the conversion to IQ and before the samples get into a block, so that recordings of the full span are clean too:

- **Learning:** the pattern is a set of 6144 lines at fixed places in the spectrum. The samples are averaged over windows of 8 periods, 4.1 ms at 12 MS/s, in which signals and noise cancel out, and an FFT of the average gives the lines. Each half of the window is weighted with a triangle, so that a strong carrier leaks less onto the lines beside it. By how much the first half differs from the whole window, each line has a variance: noise makes it small, a signal at that place large. The larger it is, the less the window counts for the line, as in a Kalman filter. The first window is enough to begin with. Later, a line follows its drift with a time constant of 0.3 s, and under a signal with one of up to 9 s. It never stops learning, always from the samples as they were before the subtraction.
- **Subtracting:** only the lines whose power is 10 times their variance, so signals aren't learned and stay as they are, also after a retune. A line that is stronger than the Airspy's can be is left out as well, as it is a steady carrier: above −50 dBFS at multiples of 1/12 of the rate, and above −68 elsewhere. Only at the edge of the span is there no limit. An inverse FFT makes a table of ci16 of the others, with a fixed random dither, so that the rounding leaves no lines.
- **Under a signal,** a line stays known from before the signal came, and its place is subtracted there too, also for data of only 600 Bd. If the signal was there from the start, a strong one hides the line, and nothing is subtracted until it is found: it is then received as it would be without the suppression.
- **Lost samples** move the pattern to another place, and subtracting it there makes the lines stronger. If libairspy says how many were lost, `Skip()` moves on by as many. If nobody does, the lines tell: each window votes for or against every known line, by whether subtracting it makes the window smaller. If the votes are against the pattern in sum, or if several lines are missing at about the same time, the learning begins afresh. The lines are back for two to five windows, and a few more with much noise or if they moved only a little.
- **Steady carriers beside lines** look a little like that, and would make it begin afresh for ever. So each time, twice as many lines have to be missing the next time, which falls back slowly.
- **A steady carrier** right on a line can't be told from one. When it goes away or begins to carry data, the votes tell that this line isn't part of the pattern, and it is left alone until it is clear again.
- **What it costs a signal:** a steady carrier within about 0.5 Hz of one of the lines, which are 1.95 kHz apart at 12 MS/s, if it isn't stronger than the limits above. One that is 1 Hz beside it keeps its level, except in the first half second. Nothing is taken from a modulation without a carrier.
- At 2.5 MS/s the lines are of another kind, and stay. So do those that the tuner receives from the crystal, such as at 100 MHz. With firmware older than 1.0.0-rc6, which can't pack, the pattern is twice as long, so half of its weakest lines stay.

Why it works like this, what it achieves, and what else was tried is in [the postmortem](airspy-spurs-postmortem.md).

### IQ balancer

A zero-IF tuner has separate analog paths for I and Q. They differ a little in gain, phase and delay, so every signal appears a second time, weaker, mirrored around the centre: y = x + c·x\*. The balancer (`dsp::IqBalancer`) finds c while it receives and subtracts the image, z = y − c·y\*.

- **c is a line over frequency,** c(f) = c0 + c1·f. The slope covers a difference in delay. One value for the whole band isn't enough: it fits the strongest station, and made the images of 9 out of 13 stations stronger in one measurement.
- **The estimate** (`dsp::IqImbalanceEstimator`) comes from the averages P(f) of |Y(f)|² and C(f) of Y(f)·Y(−f) over up to 1000 transforms per second, with 2048 bins. Two different signals at f and −f have nothing in common, so C(f) ≈ c(−f)·P(f) + c(f)·P(−f). The line is a least squares fit over all pairs of bins, each with the weight 1/(P(f)·P(−f)).
- **What would mislead it is left out:**
  - Pairs less than 10 dB above the noise, because the converter's rounding noise has no image.
  - The outer tenth of the band, where the analog filters differ most.
  - The centre, because an AM carrier there is its own mirror image: 10 kHz on both sides, but at least 8 bins, which are 31 kHz at 8 MS/s.
  - Pairs with more in common than a tenth of their power. No receiver is as bad, but two spurs of its own oscillator are like that.
- **It trusts the result only as far as it repeats itself:** the edges of a short transmission near the centre reach both sides with a fixed phase, like an image, but the next one has another phase. So the averages are kept in 16 groups, which take turns every 25 transforms, and each group gets a line of its own. The result is their mean times 1 − 8·variance/|mean|², or zero if that is negative. This is done separately for c where the signals are and for the slope, whose errors are independent: a single station says much about the first and little about the second.
- **If the signals say too little, the images stay as they are.** Bursts alone, or two equally strong stations that mirror each other, give no correction at first, or never. At a frequency far from all signals, where the line is only a guess, an image can get a few dB stronger.
- The first result takes 0.4 s, the slope a few seconds, and the averages reach back about 5 s. At sample rates below 2 MS/s, with fewer transforms, all of them take longer. A result stays while there are no signals. A new one is faded in within 20 ms.
- **Another frequency, gain or filter** changes the imbalance: with a HackRF at 96 MHz, another VGA gain or filter changed c by about as much as c itself. The measurement then starts again, and the last result stays until there is a new one. A recording doesn't say when the gain was changed, so there the old averages have to fade, which takes longer if the signals got weaker.
- The correction is a short filter on the conjugated samples. It needs six samples from after each one, and does without them at the end of a block, so the signal isn't delayed.
- It runs after the decimation, which keeps the band symmetric around the centre. A slice isn't symmetric any more, so a recorded slice can't be balanced later.

Measured with a HackRF at 20 MS/s in the FM band and at 935 MHz: I and Q arrive about 0.1 ns apart. The images are 48 to 57 dB below their signals, and with the balancer 59 to 72 dB. So it matters only for the strongest signals, and is off by default.

## Threads

Every independent consumer of samples has its own thread and its own queue. A slow or stuck consumer loses its own blocks and affects nobody else.

```
USB thread --+-- raw --------------> recorder -> disk buffer -> disk thread
             +-> front-end --+-----> recorder (slice or decimated)
                             +-----> radio 1 -> audio queue -> SDL audio
                             +-----> MetOp AHRPT -> two decode threads
                             +-----> spectrum (skips if late)
Device control thread, one per kind of SDR: tuning, gain, loss counter
Main thread: UI, spectrum FFT, drawing
```

| Thread | Work | Priority |
|---|---|---|
| USB (libhackrf's own) | Copies the transfer into a block and queues it, nothing else | Realtime |
| USB (libairspy's own) | The same, but unpacks the real samples, makes IQ of them and removes the Airspy's own lines on the way. libairspy takes them from USB in another thread, which has normal priority and more buffers of its own | Realtime |
| USB (`RtlSdrLibrary`'s, for librtlsdr) | Copies the transfer into a block and queues it, and looks for lost samples | Realtime |
| Player, instead of the USB thread | Reads the file, and delivers the blocks at the rate at which they were received | Raised |
| Envelope, for a file being played | Reads short pieces spread over the whole file once, for the level along it in the transport bar | Normal |
| Front-end | Conversion, level, DC block, shift, decimation, IQ balancer; publishes the DSP stream | Raised |
| One per demodulator | Its whole chain, up to the audio queue. That of the MetOp AHRPT decoder only cuts the signal into windows, and collects the frames | Raised |
| Decoder, two for each MetOp AHRPT decoder | A window of the signal at a time, see [there](#metop-ahrpt) | Raised |
| Recorder | Slice extraction and format conversion | Raised |
| Disk, one per radio and one for the recorder | Opens, writes and closes the files | Normal |
| Device control | All calls that configure the hardware | Normal |
| SDL audio | Mixes the audio queues | Set by SDL |
| Main | UI, spectrum FFT, drawing | Normal |

1. **Never wait for a consumer.** A push to a full queue fails at once and only that consumer misses the block.
2. **Each consumer brings its own memory.** Adding one adds its blocks to the pool, so a stuck one can't use up the blocks the others need.
3. **No locks, allocation or file access** in the USB, front-end and demodulator threads.
4. **Priorities are a bonus.** If the system refuses them, everything still runs with less margin. Only the USB thread is realtime, because the system kills the whole program if a realtime thread runs for 200 ms without sleeping. The conversion for the Airspy R2 takes 2 to 3 % of a core at 10 MS/s, but with the thread sanitizer it is too slow for that rate: such a build gets killed at once, so use it at 2.5 MS/s. On Linux the `rtkit` service grants them, so `platform/` asks it over D-Bus, on a thread that nobody waits for when quitting.

- A full-span recording without decimation takes its blocks straight from the USB thread, so it doesn't depend on any DSP but the Airspy's conversion to IQ and spur suppression. Slice and decimated recordings need the front-end, because its output is what they record.
- The HackRF begins to sample before the first USB transfer is ready, so at high rates there is always a gap in that transfer. It is thrown away and its gaps aren't counted.
- The HackRF switches to an external clock by itself when there is one. This can be shown, but not chosen.
- PPM says how much too fast the HackRF's clock runs. Both the frequency and the sample rate are corrected for it.
- The control calls of libhackrf, libairspy and librtlsdr block, and are forbidden inside their callbacks. That is why they have a thread of their own.
- **The Airspy R2** has a 12-bit converter for real samples. libairspy's own conversion to IQ leaves images of up to −28 dB near the edges of the span, so ImSDR does that itself, see [Real samples](#real-samples). Everything that was found out about the device is in [airspy-investigation.md](airspy-investigation.md).
  - **The tuner's filter** keeps out what lies below the span. The converter would fold it in at the lower edge: a station 0.2 MHz below the span would appear 0.2 MHz inside. The span is mirrored in front of the converter, so the filter's width counts from the upper edge, and a narrower one weakens the lower end of the span. The user can choose a width, from one that reaches down to the centre up to the whole rate, or leave it to Auto, which is a compromise between a weak lower end and images:

    | Rate | Auto | The firmware's own | A station 0.2 MHz below the span, with Auto | Weakened by more than 3 dB, with Auto |
    |---|---|---|---|---|
    | 12 MS/s | 11.1 MHz | 11.1 MHz | −36 dB | The lowest 0.9 MHz |
    | 10 MS/s | 9.4 MHz | 9.9 MHz | About −30 dB (estimated), instead of −8 | The lowest 0.6 MHz |
    | 6 MS/s | 5.8 MHz | 5.8 MHz | −27 dB. The next narrower filter has 4.1 MHz | The lowest 0.2 MHz |
    | 2.5 MS/s | 2.3 MHz | 2.1 MHz | −40 dB | The lowest 0.2 MHz |

    With decimation, Auto takes the narrowest filter that reaches 0.1 MHz further down than what is kept of the span.
    - **With decimation, the device is tuned lower than the centre that is shown** (`AirspyKeptCenter()`), so that the filter can be as narrow as possible. Strong stations below what is kept, or more than about 0.5 MHz above it, then don't overload the converter. Those in between reach it at full strength. What is kept then ends 0.9 MHz below the upper edge of the device's span, and the front-end shifts it to the centre. Where it doesn't fit there, without decimation and at 2.5 MS/s with 2×, it stays in the middle. At 10 MS/s with 4×, the device is tuned 2.85 MHz lower, and Auto takes 3.5 MHz.
    - Closer to the edge, stations from above the span would appear in what is kept: the mixer folds them in, and they are only weak enough from 0.7 MHz on.
    - The distance is a part of the sample rate, so the clock's error is in it already. PPM corrects the frequency before the distance is subtracted.
    - The centre can be tuned from 26.7 MHz on, the same at every rate and decimation: at 2.5 MS/s with 16×, the tuner's oscillator is then at the lowest frequency that it can reach.
    - Even far below the span, no filter weakens a signal by more than 47 to 60 dB, so a very strong station can still leave an image.
    - The filter has 64 steps. Their widths, where a signal is 3 dB down, were measured on one Airspy R2, and may differ by a step or so on another. ImSDR offers the 52 that differ when written with one decimal. There are none between 4.1 and 5.8 MHz. About 9 % above its width, a filter weakens a signal by 35 dB.
    - The firmware sets its own filter at every start, so ImSDR sets it after each. That takes 3.7 ms, which is within the first transfer.
    - A separate high-pass filter weakens the uppermost 0.4 MHz of the span at every rate. ImSDR leaves it as it is.
  - **Rates:** 12, 10, 6 and 2.5 MS/s. The firmware has 12 and 6 only since 1.0.0-rc7 (April 2016), and never lists them. ImSDR decides by the version whether it has them, as libairspy can't tell a refused rate from a failed USB transfer. This is known from the firmware's source and release notes; only 1.0.0-rc10-6 was tried. The firmware's 4.096 MS/s isn't offered.
  - libairspy takes a rate that the firmware doesn't list as that of the real samples, so twice the span, unless it converts to IQ itself: then it doubles the number on its own. So the sample type is set before the rate, as soon as the device is open.
  - The first transfer of each run is thrown away. The tuner needs up to 5 ms before there is a signal, and with USB packing, half a millisecond of garbage may come before that.
  - libairspy hands over its transfers through a queue of 8, which are 33 ms at 12 MS/s with USB packing. If that is ever full, it says how many samples were lost. The sample count goes on by as many, so everyone sees a gap of the true length. What gets lost before, in the device or on USB, it can't tell.
  - USB packing is always on. It sends 12 bits per sample instead of 16, and the samples are the same. At 12 MS/s it is 36 MB/s instead of 48, which doesn't fit through USB 2.0: 7 % of the samples were lost. ImSDR takes them from libairspy as they are and unpacks them itself, which is about four times as fast. Firmware older than 1.0.0-rc6 can't pack, and is used without it: then libairspy delivers int16.
  - The two gain presets are tables of libairspy, which ImSDR has copied, so that the manual mode can begin with the values of a preset.
  - The Bias-T would stay on, so it is switched off whenever receiving ends.
  - PPM corrects only its frequency, because it has no sample rates in between.
  - Weak lines in the spectrum are the device's own, not the conversion's: its real samples have them too. They stay at their place in the span whatever it is tuned to, and don't depend on the gain or USB packing, but some change by a few dB from start to start. As ImSDR shows them without decimation, relative to full scale:

    | Rate | Strongest lines, from the centre | Others |
    |---|---|---|
    | 12 MS/s | −2 and +2 MHz: −69 to −77 dB. 0: −72 or −91 dB, depending on the start | 13, at most −89 dB, mostly at whole MHz |
    | 10 MS/s | 0: −89 dB | 2, at −102 dB |
    | 6 MS/s | −1 MHz: −71 to −74 dB | 35 or more, at most −89 dB |
    | 2.5 MS/s | +1.246 MHz, at the edge: −80 dB | About 30, at most −84 dB |
  - In one place, bursts of about 8000 samples arrived as garbage at 12, 10 and 6 MS/s, and libairspy reported nothing. Probably that was interference on the USB cable, which ran close to the computer. In another place there were none.
  - libairspy detaches the kernel's own driver for the device (`airspy`, `/dev/swradio0`) when it opens it, so that driver needs no blacklisting.
- **The RTL-SDR** sends 8-bit unsigned IQ, which the front-end, the recorder and SigMF take as it is. All that was measured on an RTL-SDR Blog V3 is in [rtl-sdr-investigation.md](rtl-sdr-investigation.md).
  - **Rates:** only some that divide the chip's clock of 28.8 MHz evenly. The chip takes any from 0.9 to 3.2 MS/s, but others can go wrong: at 2.56, every signal shows up three more times. The clean span is where a signal is at most 5 dB weaker than in the centre, and signals from outside are at least 20 dB down:

    | Rate, MS/s | 0.96 | 1.2 | 1.44 | 1.6 | 1.8 | 1.92 | 2.4 | 2.88 | 3.2 |
    |---|---|---|---|---|---|---|---|---|---|
    | Clean span, MHz | 0.8 | 1.0 | 1.2 | 1.3 | 1.5 | 1.6 | 2.0 | 2.4 | 2.4 |
    | What the USB transfers hold, ms | 1092 | 874 | 728 | 655 | 583 | 546 | 437 | 364 | 328 |

    3.2 MS/s shows no more than 2.88, but people look for it. For a narrow span, decimating 2.4 MS/s is better than a lower rate: the edges are cleaner, and averaging the 8-bit samples gives about 3 dB more dynamic range with each halving.
  - **The tuner's filter** lets through 2.1 or 2.8 MHz, whatever the rate and the decimation. The first keeps out everything from outside the span at 2.4 MS/s, but only ±0.9 MHz stay usable. The library counts differently and has to be asked for 1.7 and 2.43 MHz (`RtlSdrFilterRequest()`). It is always set: by itself, the library would take 6 MHz at the two highest rates, which shows no more of the span than 2.8 and lets in more from above it. Another width takes 0.15 s, as the library also tunes again, but no new run.
  - **The range** is 0.5 to 1766 MHz. Below about 26 MHz, the tuner receives 64 times the frequency it is asked for, and nothing says so.
  - **HF:** so below 26.5 MHz, the antenna is connected past the tuner, straight to the converter (direct sampling), with the converter's own automatic gain. The settings of the gain and the filter then do nothing, and come back above.
    - Switching takes about 0.3 s downwards and 0.7 s upwards, and what arrives meanwhile belongs to neither frequency. So crossing 26.5 MHz begins a new run, with the end `Restarting`, like a new sample rate. A radio's recording goes on across it.
    - The converter samples at 28.8 MHz, so everything is mirrored at 14.4 MHz: from there to 26.5 MHz, signals of 2.3 to 14.4 MHz show up as strong as at their own place. Nothing can tell them apart.
    - What counts is the frequency of the tuner, not the RF. With an upconverter in front, HF comes in through the tuner.
    - The V4 has an upconverter of its own, which librtlsdr switches on by itself. So there is no direct sampling, and nothing begins a new run.
  - `rtlsdr_read_async()` blocks, so every run has a thread of its own for it. 64 transfers of 32 KiB wait for the samples.
  - The first 4 transfers of a run are thrown away, as samples may be missing in them. So is what still arrives while the transfers are cancelled at the end.
  - **Lost samples** aren't reported by the chip. `RtlSdrLossMeter` finds them by the clock, on the USB thread. It counts how late the data is against its rate. Delays on the way only add to that, so the lowest value in a window of 0.25 s is steady to a few microseconds. Once three windows in a row are more than 1 ms later than before, that much was lost. The sample count then goes on by as many, so everyone sees a gap of the true length, but about 0.75 s after the place where it belongs. A loss of less than 1 ms goes unnoticed.
  - **Tuning** takes 96 ms, always, so a drag retunes about ten times a second. The new frequency is in the samples after 60 to 68 ms already. If blocks had it only once the call has returned, about a third of the lines would be at the wrong place during a drag. So they get it after 0.7 times the length of the last such call. On HF, a call takes 27 ms, and the factor is 0.3.
  - PPM corrects only its frequency, like that of the Airspy R2.
  - After a pause of 0.3 s, the first call to the device usually fails, and some functions of librtlsdr don't say so. That of the Bias-T would even write something undefined to the chip's pins. So a call that changes nothing goes first after every pause. librtlsdr then writes "failed with -9" to stderr, which means nothing.
  - The Bias-T would stay on, so it is switched off whenever receiving ends. Nothing is ever written to the device's EEPROM.
  - **Tuners:** only the R820T, which includes the R820T2, and the R828D of the RTL-SDR Blog V4. The V4 was never tried. ImSDR treats it like the V3 apart from HF, and that comes from librtlsdr's source. Another tuner ends the run with an error that names it, as its gains, filters and frequencies differ.
  - Most sticks have the serial number 00000001. The second one with the same number becomes "00000001 #2", also for its saved settings. If two such sticks are swapped, so are their settings. Only the Bias-T isn't: once a stick was plugged in or unplugged, the switch goes off as soon as nothing is received. ImSDR looks for sticks only once a second, though: if one of two equal ones is unplugged and Play is pressed within that second, the other can get the voltage.
  - The device isn't opened when it is plugged in, as there is no firmware version to read. It would take a second, and take the device from the kernel's TV driver. So the tuner's name is only known after the first start. The TV driver needs no blacklisting.
- The spectrum FFT runs on the main thread for now. Its code knows nothing about frames, so that it can move to its own thread later.

### Why these limits

Measured on the development PC (Ryzen 9 9950X3D), with a timer in place of a real HackRF:

| | Result |
|---|---|
| libhackrf's buffer: 4 transfers of 256 KiB | 26 ms at 20 MS/s |
| USB thread wake-up with all cores overloaded | Up to 11 ms; 0.01 ms with realtime priority |
| DSP thread wake-up, same load | Up to 37 ms; 3 ms with raised priority |
| One `write()` during a large file copy | Up to 166 ms |

What the DSP needs, measured with `imsdr_benchmark` on a much slower PC (Core i7-5820K at 3.6 GHz), at 20 MS/s:

| | Of a core |
|---|---|
| One radio in WFM, from the DSP stream to the audio | 2.7%, of which 2.0% cut out its channel |
| One radio in any other mode | 1.4 to 1.7% |
| Cutting out a slice of 500 kHz or 8 MHz | 2.2% or 11% |
| Front-end: conversion, level, DC block | 0.8%, 0.7% and 1.3% |
| Decimation by 2 or 16 | 4.0% or 2.0%, and up to 0.9% more with a shift |
| Real samples to IQ, and before that unpacking them and their level, for a span of 10 MHz | 2.3% and 0.3% |
| Spur suppression, for a span of 10 MHz | About half of the conversion to IQ. Only measured on a Ryzen 9 9950X3D: 0.52% |
| IQ balancer without decimation | 5.6%, of which 2.5% for the estimate |
| Fitting one radio's audio to the clock of the sound card | Less than 0.1% |

A thread that sleeps most of the time can take more CPU time than its work needs, as a core begins with a slow clock after each sleep. On the Core i7-5820K, the Airspy's USB thread takes 4.8 % of a core at 10 MS/s, but 2.9 % if something else keeps the core awake. So compare cycles, too, when optimizing.

## IQ blocks

- Blocks are reference-counted, shared by all consumers, and never changed after they are published. They come from a pool allocated in advance.
- Each consumer has a bounded queue, and a new one for every run:

| Queue | Depth | Memory at 20 MS/s |
|---|---|---|
| Front-end, raw | 0.25 s | 10 MB |
| Recorder, raw | 0.25 s | 10 MB |
| Recorder, slice or decimated | 0.25 s | 40 MB or less |
| Decoder, later | 1 s | 160 MB |
| Radio, spectrum | 0.25 s each | 40 MB each |

- The long reserve for a slow disk comes after the recorder: a buffer of 4 s in the format that is written. That is 160 MB for the raw full span at 20 MS/s, but only 64 MB for a 4 MHz slice in ci16. It exists only while recording, except for 8 MB that the first samples need.
- The producer reads a list of queues that never changes. To add or remove a consumer, the main thread puts a new list in its place, and frees the old one when the producer can't be using it any more. So the producer needs no lock.
- A source is destroyed only after all its blocks are back in the pool.
- A pool lives for one run, so every start and stop allocates and frees many blocks of up to 1 MB, as a recording does with its disk buffer. `platform::SetUpAllocator()` keeps glibc from putting such pieces on the heap, where they left holes that the system didn't get back: the app grew to 500 MB within some hours of starting and stopping.

- A jump in the running sample count tells a consumer that it missed blocks, and how many samples.
- A gap in a recording starts a new SigMF capture segment whose `core:global_index` shows its length. The metadata file is written at the start of a recording, and a WAV header is brought up to date every second, so the data stays usable after a crash.

## Module control

The UI never calls into a running module. It sets the state the module should have, and the module's own thread applies it between two blocks. For a source, the device control thread applies the hardware settings.

Once per frame, before the UI is drawn, the engine fetches the status of every module and checks the rules that involve more than one of them, such as the SDR span.

## Signal processing code

- **CPU**: our own SIMD library in `dsp/`, with no external DSP dependency. The minimum CPU has AVX2 and FMA; there is no run-time choice of instruction set.
- `base/` has a small wrapper around the SIMD types. Algorithms use only that, never raw intrinsics.
- What finds the frames of a digital signal is in `dsp/`, see [Frames and symbols](#frames-and-symbols). What comes after the symbols, such as error correction, is in `bitstream/`, see [Bits and frames](#bits-and-frames).
- There are no scalar C++ versions. The reference implementations are written in Python with numpy, and tests compare the C++ output with them.
- **GPU**: our own FFT in Vulkan compute shaders, for forward transforms of 1024 to 262,144 samples, powers of two. Memory is what limits it, not arithmetic, so a sample goes there only once on its way:
  - A transform is calculated as a matrix, in two halves (the four-step algorithm). `FftColumns.comp` windows the samples and transforms the columns; `FftRows.comp` transforms the rows and adds up the power of many transforms, so that only the sums go to memory. Within a half, each workgroup does its 32 to 512 points in shared memory, in stages of radix 8 and 4 (Stockham's algorithm).
  - The transforms go through in batches of 2 MB, so that the second half finds the results of the first one in the cache. Below 16,384 samples, a batch is divided into parts with sums of their own, because its few short rows wouldn't keep the GPU busy; `FinishLine.comp` adds up the parts at the end of a line.
  - Twiddle factors are precomputed, because Vulkan doesn't guarantee accurate `sin` and `cos`. Most are products of a few from the table, as looking all of them up is slower. The window is interpolated between at most 8192 values.
  - The buffers of these two shaders are bound, with push descriptors, instead of passed as addresses: that is faster on Intel's GPUs, and lets Vulkan's validation find a missing barrier between them.
  - The largest workgroups have 256 invocations and 32 KB of shared memory, more than Vulkan guarantees. `gpu::Device` only takes a GPU that allows them and has the extension for push descriptors, as those of desktops do.
  - Tests compare it with numpy, on the real GPU and on `llvmpipe`, a Vulkan driver that runs on the CPU.
  - At 20 MS/s, it takes 7 to 15 % of the integrated GPU of a Core i5-1035G1, a laptop's, and less than 1 % of a GeForce RTX 5080. Why it works like this, what else was tried, and the same for the waterfall is in [the postmortem](gpu-optim-postmortem.md).
- `gpu::Constellation` draws the symbols of a digital signal, up to 4096 in each of the last four batches, with two more shaders. The first runs once for each symbol and adds its dot to the pixels that it covers, with soft edges; the second turns the sums into opacities. What is added is the logarithm of how much still shines through, so dots lie over one another as if they had been drawn one by one, whatever their order. The CPU only copies the symbols, and ImGui shows the picture as one image. `ui::ConstellationView` has it drawn again only when it looks different: 2048 dots take 17 µs on a GeForce RTX 5080, and 0.2 ms on `llvmpipe`.
- Shaders are GLSL in `gpu/shaders/`. The build compiles them with `glslc` and embeds them in the program. All but those of the FFT reach their buffers through addresses in their push constants, so they need no descriptors.

## Spectrum timing

- The FFT runs on its own clock, the line rate. Each line updates the trace and feeds the waterfall.
- Every sample is used. A line is the average of all the FFTs since the previous line. Averages are taken over power, not dB.
- FFTs overlap by 75%, a constant in the code. The window fades out both ends of an FFT, so with less overlap some samples would hardly count. When lines follow each other faster than that, as with a large FFT at a low sample rate, they overlap more, so that every line has an FFT of its own.
- No FFT contains samples from both sides of a gap, a jump or a retune, and no line has FFTs of two frequencies. A line with a retune in it shows the newest frequency that has an FFT by the line's end. The line rate stays the same.
- A new run and a new sample rate drop what isn't in a line yet. So the first line after them has nothing from before, which may be long over.
- While the user drags the picture, every frame retunes the SDR, up to 160 times a second on a fast display. A source gives all of a block one frequency, and a block is one USB transfer, so a stretch between two retunes is then one transfer or a few: at the least 131,072 samples with the HackRF, 49,152 with the Airspy and 16,384 with the RTL-SDR, divided by the decimation. That is often less than one FFT: with decimation, with a large FFT size, or with the Airspy at 2.5 MS/s, where a transfer takes 20 ms. So when a gap, a jump or a retune comes before the first FFT, the samples until then get one of their own, if they are at least 1024. The window is stretched over just these samples, and zeros fill up the rest, so the line has as many bins as any other. Signals keep their level, but their peaks are wider and the noise floor is higher, as with a smaller FFT size. A line never contains both such short FFTs and whole ones: whole ones replace a short one of the same frequency.
- The Averaging setting (Off, 2, 4, 8) averages the trace over the last N lines. The waterfall always gets the single lines, so it doesn't smear.
- If the spectrum falls behind, it skips blocks and builds the line from what it got.
- The FFT's results go back to the CPU, where the trace and the waterfall pick them up. `gpu::SpectrumAnalyzer` does all of this and never waits for the GPU.
- Waterfall speed (1×, 1/2, 1/4, 1/8) merges lines per row and keeps the strongest value.
- `gpu::Waterfall` keeps the history in 272 MB of the GPU's memory, with 16 bits for each level: 2048 rows of 65,536 bins, or 4096 rows if they are shorter. Every row also keeps the range of frequencies that it was received with. So a retune, zoom, or a change of the levels or the palette just draws the same history again. While the view stays the same, only the rows that got a new line are drawn: the pixels of the last picture are kept as a ring of rows, each with the version of the history row that it shows.
- Each row of the history also has the strongest level of every 16 bins. When a pixel covers hundreds of bins, it takes most of them from there, and gets the same level about 20 times faster.
- The palettes Navy, Crimson and hax0r match the themes of these names: they begin with the theme's `wellFill`, so that an empty waterfall looks like the spectrum above it. Navy and Crimson get lighter all the way, so that a stronger signal is always brighter. hax0r is Classic with green in place of blue: it goes on through yellow and red to white, at the same levels. Changing the theme doesn't change the palette.
- The history and the averages keep their frequencies without the converter's LO. It is added when they are drawn, so a new LO relabels what was received before, too, and the picture doesn't move. The picture starts empty with another source, and when a converter begins or stops to mirror, because the old one would be upside down.
- The trace and the waterfall show the strongest of the bins that fall into one pixel, so zooming out doesn't lose a narrow signal.
- `ui::LiveSpectrum` connects all this to the DSP stream. It runs on the main thread once per turn of the main loop, also while the window is minimised.
- The frame cap limits drawing only. Its steps are whole divisors of the display's refresh rate; the default is vsync. Between two frames the main loop goes on turning about once per refresh, so the spectrum and the modules are updated as often as with vsync. `ui::FramePacer` decides which turns draw: a frame is due a whole number of refreshes after the last one, and a turn up to half a refresh early draws it, as the frame waits for the next refresh anyway. The same rule slows the loop down when no monitor is on: there is no vsync then, and the loop would otherwise turn without a break.

## Frequencies and tuning

- The UI shows RF everywhere. A converter only recalculates frequencies and never touches the hardware settings. A played file already stores the RF, so the converter isn't used and its key is greyed out.

| Converter | RF |
|---|---|
| Down-converter, LO below RF | SDR + LO |
| Up-converter | SDR − LO |
| LO above RF | LO − SDR; the signal arrives mirrored and the front-end flips it back |

- The dial, a drag with the right button and the converter's popover all work in RF. The engine calculates the tuner's frequency, which stays where it is when the converter changes. While the picture is dragged, the frequency is a round number, with steps of 1 kHz or finer, at most one pixel wide. With the offset lock on, it is instead the one that puts the selected band on its grid, see below.
- The wheel zooms into the span, down to 50 kHz. A drag with the middle button moves the visible part, anywhere in the spectrum, the axis or the waterfall, and so does the scroll bar under the axis, whose thumb fills it while everything is visible. Neither retunes the SDR, so both also work with a file and while the SDR is locked. They stop at the ends of the span, and the picture waits there until the mouse is back at the frequency that was grabbed. The wheel is ignored while the middle button is down, because pressing it easily turns it a little.
- **The view follows the band that the user tunes.** Whenever a radio or the slice is tuned itself, with its dial, a drag, a click in the spectrum or a bookmark, the visible part moves just far enough to show its whole band, or its centre if the band is too wide. All of these end in `Receiver::MoveBand()`, which remembers the band, and `ui::MainView` takes it from there at the start of the next frame, when the span is already the new one. A band that only moves along with the SDR, or because the span rule moves it, isn't followed: otherwise a drag with the right button would fight with the view.
- `ui::FrequencyZoom` keeps the visible part relative to the centre of the span, so a retune moves it along. `ui::SpectrumNavigation` turns the wheel, the two buttons and the scroll bar into changes of it, or into a new centre for the SDR. While one of the buttons drags, it is ImGui's active item, so no other button begins something else, and it doesn't begin itself while something else is held.
- Demodulators and the slice always stay inside the SDR span. A band that sticks out is moved inwards, whether the cause is a retune of the SDR, a wider mode or filter, or a lower sample rate.
- A band can say that it needs only its inner part (`Band::neededReach`). Then only that has to stay inside the span, and the rest may be cut off. MetOp AHRPT needs ±1.1 MHz of its ±1.87 MHz, so with an RTL-SDR at 2.4 MS/s it can be up to 100 kHz beside the centre. Where the span ends inside such a band, `ui::BandOverlay` draws a hatched strip, in the spectrum and the waterfall, with a tag that says how much is cut off: "667 kHz cut off". It turns to the warning colour once the end lies inside the part that is needed, which happens only in a span that is too narrow for it.
- Tuning a demodulator past the edge with its dial, a click in the spectrum or a bookmark retunes the SDR, just enough. Dragging the band in the spectrum stops at the edge.
- **The offset lock** (`Receiver::SetOffsetLock()`) keeps the demodulators and the slice at their distance from the SDR's centre: while it is on, whatever tunes the SDR moves all of them as far as the SDR really got. That is its dial, a drag, a Baseband bookmark, or a demodulator that is tuned past the edge. For a radio, that is a retune as with its own dial. One that is tuned inside the span with its dial, or dragged by its tag, moves alone and keeps its new distance. The receiver stores no distances, it only shifts the bands. That can't drift, because the tuner and every band are at whole Hz. Another source, a file, another converter and a restored session aren't tuning, so they shift nothing: the demodulators stay on their stations, as long as those lie inside the new span. A file that doesn't reach that far takes them into its own span, and they stay there when the SDR is back, with the lock as without it.
  - With the lock on, a drag with the right button lands the selected band on its own grid, the one that dragging the band itself has. So the first step brings a band that is off its grid onto it, and at an end of the SDR's range the drag stops at the last step. It begins only after ImGui's drag threshold, as with a band. `ui::OffsetLockKey` makes the grid, a `ui::SpanGrid`, and `ui::SpectrumNavigation` rounds to it. While the source is selected, or the recorder in Full mode, there is no band and so no grid: the drag is as without the lock, and the bands still move along.
  - The dial of the SDR ignores the grid.
  - A click in the spectrum and a bookmark go to a signal, so with the lock on they retune the SDR also inside the span (`Receiver::TuneBandWithSdr()`): it moves by as much as the band has to, and takes the others along. Where the SDR can't get that far, at the end of its range or while it is locked, the band goes the rest of the way alone. A bookmark that adds a radio, or switches the recorder to Slice, moves only that band, as it had no distance before.
- In the spectrum, each band has a passband, a centre line and a tag at the top, "2 · USB · 14.200", with the number only while there is more than one band of its kind. The waterfall repeats its edges, dashed. The selected band is in the accent colour and drawn last; it has grips on its edges where they can be dragged (not in WFM). The left button on the tag or the centre line selects the band, and dragging moves it on the grid of its mode, which the user picks in its popover. Nothing moves before the mouse has gone ImGui's drag threshold, so that a click on a band only selects, also one that lies off its grid. An edge selects too, and drags with the same rounding as the picture, but not past the edge of the span; a tag beside it shows the edge's distance from the centre, "high 2700 Hz". `ui::BandOverlay` draws all this and turns the mouse into actions, and `ui::MainView` hands them to the engine. Whatever was drawn before in the spectrum, such as the level labels, takes the mouse first.
- A left click beside the tags, centre lines and edges, or anywhere in the waterfall, tunes the selected band to the frequency under the mouse, rounded to the band's own grid. It counts when the button is released within the drag threshold, so that a drag which misses a tag tunes nothing. The second click of a double click is ignored: with the offset lock on, the picture has moved by then, and another signal is under the mouse. It does nothing while the source is selected, or the recorder in Full mode, or while the slice is locked by its recording. `ui::BandOverlay` turns it into an action too.
- A dashed line marks the centre of the span, where reception is poor: in the spectrum behind everything but the grid, and fainter in the waterfall. It is no control, so a click there tunes as beside it. `ui::SpectrumView` draws it.
- One module is selected at a time, by a click on its window's header or on its band. The second dial follows it; while the source is selected, it says DEMOD and shows dashes.
- The source reports its tunable range: normally everything the hardware can receive through the current converter, but only the current span while the SDR is locked or a file is played. Dials stop at its ends, and bookmarks that don't fit into it are greyed out. While the SDR is locked, bookmarks of slices and Baseband bookmarks are always greyed out. With a file, Baseband bookmarks are too.
- A band can be wider than the whole span: 2 MS/s decimated by 16 leaves 125 kHz, less than any WFM filter. The radio is then silent, and a slice can't be recorded. The header of the window says why. MetOp AHRPT tries it anyway.
- No SDR says which sample is the first on a new frequency. Around a retune, up to one USB transfer of samples may be marked with the wrong one. With the HackRF, that is 6.5 ms at 20 MS/s and 65 ms at 2 MS/s; with the Airspy, 4.1 ms at 12 MS/s and 20 ms at 2.5 MS/s; with the RTL-SDR, 5.1 ms at 3.2 MS/s and 17 ms at 0.96 MS/s. If the SDR is retuned several times during one transfer, as in a fast drag at a low rate, the spectrum can show a signal at more than one place.
- Bookmarks store the band in absolute RF and the module's state, and nothing about the converter. Of the state they have only what it takes to receive the signal again, for a radio the mode and the settings of that mode. Applying one leaves the rest alone: the other modes, label, volume and recording settings.
- The spectrum shows a bookmark as a tag at the bottom, with its name, which applies it with a click. Where it lies on a band, it gets the mouse first. Tags in the outer 2 % of the view aren't drawn, as they would reach too far beyond its edge.

## Recording

- **Native tag**: bytes are written verbatim, except with a mirroring converter (see below). ci16 and cf32 are optional, for programs that can't read the native type.
- **cf32 tag** (decimated or slice): ci16 by default, with ±1.0 at ±16384. cf32 when the effective bits exceed about 14, or when the user picks it.
- **A slice** has the sample rate of its width: 500 kHz, 1, 2, 4 or 8 MHz. `dsp::DownConverter` cuts it out, as it does with a radio's channel, and keeps its inner 90% free of folded signals.
- No dither and no noise shaping: the signal's own noise is well above one ci16 step.
- **SDR lock:** a module can ask for it while it records, because an interruption would ruin data such as HRPT. The SDR's tuning, sample rate, decimation, analog filter and PPM correction are then locked, and so are all converter settings. The baseband recorder uses it in Full and Slice mode, and so does the MetOp AHRPT decoder. Radio doesn't: a short pop in the audio does no harm.
- So a baseband recording is one file with one sample rate and one centre frequency. Lost samples, and a jump in a file being played, begin a new capture segment. A looping file is one continuous signal: going back to the start is not a jump.
- The baseband recorder also records from a file being played: Slice cuts a part out of a wide recording. Full converts it to another format or, with the player's decimation on, to a lower sample rate; with neither, it copies the file's own bytes.
- A recording keeps the time at which the signal was received, also when it is made from a file.
- A radio's audio file continues when the sample rate or decimation changes, because its own rate stays the same.
- When the source stops or the disk is full, the recording ends and REC is released. The next start of the source doesn't record by itself.
- Pressing REC while the source is stopped arms the recording: it starts with the first sample after Play.
- While the baseband recorder records, its capture mode and format and the slice's width and frequency are locked too.
- An existing file is never overwritten: the new one gets "_2", "_3" and so on at the end of its name.
- Names come from a pattern that each module has, such as "{date} {time} {mode} {freq}", which gives "2026-12-13 08-30-15 UTC WFM 96.6 MHz.wav". The time is that of the first sample. The folder is a pattern too: "/iq/{year}-{month}" gives "/iq/2026-12". Each module registers the macros that can stand in both; they are in `interfaces.md`, under "Writing files". The folder is made when a recording begins in it. Why it works like this, and what was decided against, is in [the postmortem](folder-patterns-postmortem.md).
- Each module that records has a disk thread with a buffer of 4 s. Writing never waits: when the buffer is full, a block is lost, as with any other queue.
- A recording can be read whatever happens to the program: SigMF metadata is complete before the first sample and is replaced in one step for each segment, and every second the data goes to the system and a WAV header is brought up to date. A crash loses at most that second and what was in the buffer.
- Baseband format: SigMF. FLAC and WAV/RF64 may come later.
- Audio format: WAV first, 16-bit at 48 kHz, as RF64 beyond 4 GB. FLAC comes later and is then the default. The file is always stereo, because a radio can change between WFM and a mono mode while it records. It holds the audio before the volume, with 1.0 at full scale.
- Frames of a satellite: CADU, with nothing in the file but the frames, each with its sync marker.
- A radio can leave out everything while its squelch is closed. It stays one file, so the times of the single transmissions are lost. Each transmission keeps its fade-out, so it doesn't end with a click.
- Only standard SigMF fields, no extension of our own. `core:frequency` is the RF centre, so the player needs no converter. Device, gain, converter and processing go into `core:description` as readable text, as they are when the file begins.
- Every recording is upright. With a mirroring converter, the recorder swaps I and Q of raw samples as it writes them.
- Removing a module, stopping or quitting always flushes, writes the header or trailer, and closes the file.

## Files that are played

The player opens SigMF recordings and raw files, which have only samples of IQ. It has to know the format, the sample rate and the centre frequency. The first of these that has all three gives the file its state:

| State | Has the values if |
|---|---|
| **Metadata** | The `.sigmf-meta` file with the name of the recording says all three. It is looked for beside a raw file too: `pass.sigmf-meta` for `pass.cs8` |
| **File name** | It is a raw file whose name has `<rate>SPS_<frequency>Hz` somewhere, as SatDump writes it: `2026-04-18_08-42-10_6000000SPS_1701300000Hz.cs8`. The extension is the format of the samples, and the time, in UTC, is taken if it stands right before the rate. SatDump can add milliseconds to it |
| **Guess** | Always. What the metadata says is kept, and the format of a raw file is that of its extension. The rest is ci16, 1 MS/s and 0 MHz |

- Raw files are `.cs8`, `.cu8`, `.cs16` and `.cf32`, or `.s8`, `.u8`, `.s16` and `.f32`, as SatDump named them before version 1.2. They have I and Q in turn, without a header. SatDump also writes `.cs32`, `.wav` and `.ziq`, which the player refuses.
- SigMF requires neither a sample rate nor a frequency, so a good metadata file can lack either. A rate below 1 S/s, or a frequency above 1 THz, counts as missing.
- A metadata file that is damaged, or is missing beside a `.sigmf-data` file, is no reason to refuse a recording. The status bar says what was wrong until the user presses Play.
- As soon as the user edits one of the values, the file has a fourth state, **Edited**, until it is opened again. Only a guess has a warning in the player's header.
- A recording that is made from the player gets the rate and the centre that are played, also if they are guesses.
- A span around 0 MHz plays like any other: the axis goes below zero, and radios can be tuned there.
- Metadata that names something that ImSDR can't play is one, as the samples would be played as what they are not: real samples, another type than ci8, cu8, ci16_le and cf32_le, several channels, headers between the samples, or a rate above 100 MS/s.

## Failures

| Event | Behaviour |
|---|---|
| SDR unplugged | Receiving stops and Play greys out. After replugging, Play works again but receiving doesn't restart by itself |
| No device at startup | The source picker starts on the baseband player |
| Dropped samples | The status bar's readouts turn to the warning colour, see "Status bar" |
| Disk full | Recording stops and REC is released. The key keeps the warning colour until it is pressed again, and the header says so |
| File can't be played | A dialog says why, and nothing changes: the source from before goes on, also if it is receiving or being recorded |
| File of the last session can't be played | The player shows the reason under the file's name, without a dialog, as the file may be on a disk that isn't there today |
| SigMF file with more than one centre frequency | The player uses the first one for the whole file. Our own recordings have one, unless the SDR was retuned right before REC |

## Status bar

- **Buffer**: the fullest queue or disk buffer, not counting the spectrum.
- **Dropped**: how many times the HackRF, the RTL-SDR, a demodulator or the recorder lost samples. It counts gaps, not samples, because the HackRF's firmware reports only how many gaps there were and the longest one. This needs USB API 1.06 or newer. Of the Airspy only those are known that libairspy's queue had no room for, and they aren't counted yet. Blocks skipped by the spectrum don't count.
- A gap counts only where it happened. Samples lost in the raw queue in front of the front-end are missing for every radio, but count once, for the SDR.
- Once a gap was counted, both readouts are in the warning colour until the source starts again. That is the theme's `warn`, such as amber in Navy and orange in hax0r.
- While either is hovered, a tooltip breaks both down per module (the plate `StatusTooltip` on the canvas): how full its queue is, and its gaps as "1 gap, 210 ms" or "2 gaps, longest 1.6 ms", the only length that the HackRF tells. A row's percentage and meter have the warning colour while its queue is full, its gaps once it has any. The SDR's row shows the raw queue in front of the front-end, with the gaps of the hardware counted in. Below a rule, in muted text, the spectrum's queue and how many blocks it skipped.
- Each thread keeps its own atomic counters and the UI only reads them.
- **CPU**: what all threads of ImSDR together need, in percent of one core, as in `top`. So it can be over 100 %.
- The text at the left end describes the source's hardware or file. If the source can't start or has stopped by itself, the reason takes its place.

## Radio

One chain for each radio, on its own thread. All rates are exact, whatever the source's rate is:

1. `dsp::DownConverter` moves the radio's frequency to the middle and divides the rate by a power of two with a [`dsp::Decimator`](#decimation), and a `dsp::Resampler` brings it to that of the channel. It does this in short pieces that stay in the CPU's fast caches. In WFM only the channel itself is free of folded signals, as the band filter follows at once. In the other modes all of the 48 kHz are, because the noise blanker listens to them.
2. In AM, SSB and CW the noise blanker silences short pulses, before the filter would spread them.
3. `dsp::BandFilter` keeps what is between the two edges of the band. It can change them while it runs. It designs the taps of a [`dsp::FirFilter`](#filters), which the matched filter of RDS also uses.
4. The demodulator makes audio of it, at exactly 48 kHz by the clock of the signal. In WFM, stereo and RDS take what the FM demodulator gives first, the multiplex. SSB's channel goes through the automatic notch and the noise reduction first, CW's through the peak filter.
5. In AM, SSB and CW the automatic gain brings it to the same loudness. AM's audio goes through the automatic notch after it.
6. The squelch, and in NFM the tone squelch, fade it in and out.

| | WFM | NFM | AM | USB, LSB | CW |
|---|---|---|---|---|---|
| Channel rate | 384 kHz | 48 kHz | 48 kHz | 48 kHz | 48 kHz |
| Filter keys | 150, 200, 250 kHz | 8, 12.5, 16, 25 kHz | 6, 9, 12 kHz | 1.8, 2.4, 2.7, 3.0 kHz | 100, 250, 500 Hz, 1 kHz |
| Filter falls off within | 30 kHz | 300 Hz | 300 Hz | 300 Hz | 100 Hz |
| Demodulator | The phase from one sample to the next. 75 kHz of deviation is the full scale | The same, with 5 kHz | The envelope, or the part in phase with the carrier (sync) | The real part | The real part, after moving the carrier up by the pitch |
| Audio | Stereo while the station sends a pilot tone. Up to 15 kHz; the pilot tone at 19 kHz is gone | 300 Hz to 3 kHz. Without de-emphasis up to the filter's edge, and without the sub-audio cut from 0 Hz | The carrier's average is taken away | What the filter keeps | A tone at the pitch, 500 to 800 Hz |
| De-emphasis | 50 µs, 75 µs or off, within 0.1 dB of the analog network | 750 µs or off, the same at 1 kHz | | | |
| Automatic gain, slow | | | Decay 1 s | Hang 500 ms, decay 1 s | Hang 300 ms, decay 0.5 s |
| Automatic gain, fast | | | Decay 0.2 s | Hang 200 ms, decay 0.2 s | Hang 100 ms, decay 0.1 s |
| Against noise | | Tone squelch | Noise blanker, automatic notch | Noise blanker, automatic notch, noise reduction | Noise blanker, peak filter |
| Delay of those, also when off | | | 4 + 1024 samples | 4 + 1024 samples | 4 samples |

- The filter's width is measured where it halves the signal. NFM, AM and CW are symmetric around the carrier: NFM is 3 to 30 kHz wide, AM 2 to 30 kHz, CW 50 Hz to 3 kHz. The edges of SSB lie between 0 and 6 kHz, at least 200 Hz apart, the lower one below 1 kHz. WFM takes the nearest key. The keys of SSB put the lower edge at 300 Hz and the upper one at 300 Hz plus the width.
- LSB is USB mirrored: its edges are below the carrier.
- Each mode keeps its own filter, squelch, automatic gain and options, so a switch back to a mode brings them back. The popover's Reset sets those of the current mode to their defaults. A bookmark stores those of its mode.
- The offset of the oscillator is calculated for each block, from the block's frequency and the radio's. The phase is a 64-bit integer, so it never jumps and never loses precision.
- Without noise, everything that the receiver adds to a tone is at least 85 dB below it. With noise it is as good as the reference in numpy. The other sideband is at least 60 dB down.
- While a band isn't entirely inside the span of a block, the radio gives silence of the same length.
- A gap in the samples isn't filled. It makes a short pop.
- The volume is squared, because the ear hears half the amplitude as only a little quieter. At 0 the radio is muted.
- A new radio begins in the middle of the span, in WFM, and set up like the radio that was selected last. If there is none, it is set up like the one that was removed last, also in an earlier session. It doesn't take over the label, the volume, the mode, the squelch and the CTCSS tone, so an old squelch can't keep it silent. A new MetOp AHRPT decoder takes over all but the label.

### Pieces

The chain decides things after each piece of 5 ms: whether the squelch opens and whether a switch can begin. The pieces are counted from the start of the stream, not from the start of a block, so the audio doesn't depend on the lengths of the blocks.

- Changing the mode, or AM's detector, fades out over 5 ms first. Then the chain resets the filters and the demodulator, and stays silent for 60 ms while they fill with the signal, so that nothing is left of the old mode. Then it fades in. Other settings change at once, between two blocks.
- `dsp::Fader` fades in and out linearly over 5 ms, so neither the squelch nor a switch clicks.

### Squelch

`dsp::Squelch` compares the power in the filter, in dBFS, with the threshold, which goes from −130 to 0 dB or is off.

- It smooths the power over 10 ms, in dB, so a short dip in a strong signal doesn't close it, and it closes within about 75 ms.
- It opens at the threshold and closes 3 dB below it, so that a signal close to the threshold doesn't chatter.
- It stays open for 50 ms after the signal falls below, so that gaps in speech don't close it. In SSB and CW nothing is sent in such gaps, so it stays open for 500 ms there.

### Automatic gain

`dsp::AutomaticGain` brings every signal to half the full scale. It works on pieces of 1 ms:

- The level is the highest peak of the piece. The gain falls at once to the level of a stronger piece. It stays there for the hang, counted from the last piece that was at least as strong as the level, and then rises again with a time constant, the decay. Weaker pieces don't restart the hang, not even those within a few dB, as they would keep the gain of a steady signal too low after a stronger one. AM has no hang: its level is the carrier, which never pauses.
- Each of AM, SSB and CW keeps its own hang, decay, highest gain and fixed gain. The keys Slow and Fast are presets of the hang and the decay, which differ by mode (see the table above); a key is lit only while both are its own. AM and SSB start slow, CW fast, for the short gaps between characters.
- The gain never rises above the highest gain, 20 to 100 dB and 100 dB at first, so that noise alone isn't brought up without end.
- The audio is delayed by 2 ms, so the gain has already fallen when a strong signal begins. Between the pieces, the gain changes along a line, so it doesn't click.
- Off is a fixed gain instead, 0 to 100 dB and 40 dB at first, reached within one piece. The audio is delayed all the same, and turned on again, the automatic gain starts from the fixed gain's level. A new chain starts with a gain of 100, 40 dB, and falls within the first piece if the highest gain is lower.
- In AM the level is the carrier, so the modulation doesn't pump the gain. Only while the carrier's average catches up with a stronger signal is it half the detected signal. In SSB and CW it is the signal's magnitude.
- WFM and NFM have none. Their audio is as loud as the deviation, whatever the signal's strength, so their settings popover has no AGC section.

### Noise and interference

Each of these has its own setting in each mode, and the defaults are those of the design: on in SSB and CW, off in AM, where a notch would also take away long notes of music. Off, the blanker and the spectral filter still delay the signal and follow it, so that turning one on neither jumps nor has to learn the signal first.

- `dsp::NoiseBlanker` works on the 48 kHz channel, before the band filter. A sample more than 8 times the average magnitude is a pulse; it and the 4 samples on each side become silence. The average follows the signal within 5 ms and counts a pulse only up to the threshold. With 100 pulses a second, it makes SSB's audio more than 10 dB clearer, and it leaves a clean signal more than 35 dB clean. NFM has none: its demodulator ignores the amplitude.
  - A CW signal up to 40 dB above the noise in 500 Hz keeps all of its keying. A stronger one, 60 dB above, rises faster than the average follows, and loses under a millisecond at the start of each key-down.
- `dsp::SpectralFilter` changes the spectrum in pieces of 1024 samples, 21 ms, that overlap by half, with the square root of a Hann window before and after the FFT (`dsp::Fft`). It works on SSB's complex channel, and on AM's audio after the automatic gain, so that the gain's levels, which follow the carrier, aren't 21 ms ahead of it. The notch only weakens, so the audio stays below the gain's target.
  - Both of its parts use `dsp::SlidingMinimum`, the minimum of each bin over a window of a few parts. It follows the power down at once and up when the window has passed, so that it also works again after silence, as when the band was outside the span.
  - Automatic notch: a bin is a steady tone, such as the whistle of a carrier nearby, if its minimum over 0.4 to 0.5 s is 15 dB above the average minimum of the bins 4 and 6 bins away, and not below either neighbour. It and 2 bins on each side are taken away, with a gain that moves 30% of the way each piece, so it doesn't click. The minimum of the power is smoothed a little first. A voice's harmonics glide and pause within the window, down to the noise, so a voice 25 dB above the noise keeps its level; a tone is gone by 30 dB within 0.7 s. A tone in the middle of the voice takes the voice's part at its frequency with it, up to 6 dB of a voice whose formant is there. Steady test tones count as tones too.
  - Noise reduction: a Wiener gain for each bin, with the signal to noise ratio "decision directed", 98% from the piece before, so that the noise doesn't warble. The noise is the minimum of the power, smoothed over about 3 pieces, over 1.5 to 1.75 s, times 3.2, the distance from that minimum to the average of noise. Low takes away the noise once and weakens a bin by at most 12 dB; high takes it away twice and by at most 20 dB. Noise alone goes down by those 12 or 20 dB. Voice 5 to 20 dB above the noise becomes at least 4 dB clearer with low and 6 dB with high. A steady tone also counts as noise.
- `dsp::PeakFilter`: CW, before the pitch shift, at 0 Hz: two complex one-pole filters at 78 Hz, which halve the power at ±50 Hz. With the 500 Hz filter, the noise is that of about 120 Hz, so the signal stands about 6 dB higher, and a key-down still reaches its full level.
- `dsp::ToneSquelch`: CTCSS, the 51 tones from 67.0 to 254.1 Hz. It takes NFM's demodulated signal before any filter, brings it to 1200 Hz with a resampler, and mixes it with each tone, followed by two one-pole filters at 1.5 Hz. It is open while the chosen tone is the strongest, above 2% of the full deviation and 1.5 times as strong as any other. It opens within 0.25 s, 0.45 s for the closest pair, 150.0 and 151.4 Hz, once its filters have told the tone from its neighbours, and closes 0.32 s after the tone ends. The decision is made after each piece of the chain, like the squelch's, and both have to be open.

### AM

The carrier is the average of the detected signal over about 30 ms, through two one-pole filters at 5 Hz. It is taken from the audio, so that only the modulation is heard. Every 20 ms, if the average of those 20 ms is more than twice or less than half of the carrier, and the change is more than a quarter of the signal's average strength, the carrier slides to that average within 5 ms: a fading signal doesn't wait for the filters, and a step would click. In sync, noise alone moves the average of the part in phase a little around 0. Against its strength that is small, so the carrier stays and the noise only hisses.

- The envelope is `|x|`. It is simple and never loses the carrier, but where the carrier fades below the sidebands it distorts.
- Sync locks a PLL to the carrier and takes the part of the signal in phase with it. This keeps the audio clean through fades, so it is the default. The loop has a bandwidth of 30 Hz and its error is measured against the signal's average strength over the last 20 ms, so that noise in a fade barely moves it. Not against the carrier, which is near 0 until the loop is locked.
- The loop finds a carrier up to 3 kHz away by itself: if the part in phase is less than half of the signal over 20 ms, it isn't locked, and it jumps to the average frequency of the signal near the carrier, below 500 Hz.

### Stereo

The FM demodulator of WFM gives the multiplex at 384 kHz: the sum of both channels up to 15 kHz, the pilot tone at 19 kHz, their difference on a carrier at 38 kHz without the carrier itself, and the RDS at 57 kHz. `dsp::StereoDecoder` makes left and right of it. Then a `dsp::Decimator` by 4 and a resampler from 96 to 48 kHz keep only the audio. The resampler's filter is steep, as the pilot is close to the audio, and at a quarter of the rate it is a quarter as long.

- A PLL follows the pilot tone once for each 32 samples, with a bandwidth of 10 Hz. Its error is measured against the pilot's usual level, 9 % of the deviation, so that without a pilot, noise hardly moves it: after a minute of noise it still finds a pilot within 0.1 s.
- The audio is stereo while the setting is on and the pilot's part in phase with the loop, averaged at 5 Hz, is above 3 %, with less than half of that across. It goes back to mono below 2 %, or when the part across is more than that in phase. In between it stays as it is, so that it doesn't flicker. Each switch blends over 20 ms.
- The difference is the multiplex times the doubled pilot's carrier. The discriminator weakens 38 kHz by 0.14 dB against the audio near 0 Hz, which would leave −42 dB of each channel in the other one, so the difference is made louder by as much.
- A station that uses all of its deviation for one channel loses some of its sidebands in the 200 kHz filter: about −41 dB of that channel then gets into the other one. With the 250 kHz filter, or at the levels of real programmes, it is below −55 dB.
- Retuning doesn't reset the decoder: it follows another station's pilot by itself, and blends when that decides otherwise. A switch of mode resets it while the audio is silent.
- There is no stereo indicator in the radio's window. Whether it is stereo is in the radio's status.

### RDS

`dsp::RdsDemodulator` makes bits of the RDS in the multiplex, and `dsp::RdsDecoder` puts together what they say.

- The subcarrier at 57 kHz is moved to 0 Hz, down to a rate of 19 kHz and filtered to ±2.4 kHz. A filter matched to the shape of the transmitter's chips follows, 65 taps long: its spectrum is cos(πf / (4 × 1187.5 Hz)) up to 2375 Hz.
- A Costas loop with a bandwidth of 20 Hz finds the subcarrier's phase, without the pilot, so that it works also where the station's RDS isn't tied to it.
- The Gardner method finds the middle of each chip, with 8 samples for each. A bit is two chips of opposite sign. Which two belong together is decided by which pairing has kept the larger differences recently. The bits are sent as the difference to the bit before.
- At a carrier to noise ratio of 20 dB there are no bit errors, and up to ±100 ppm off the nominal bit rate are no problem.
- The decoder finds the blocks by their check bits: what is left after dividing the 26 bits by the check polynomial is the block's offset word. Two blocks in the right order at the right distance start it. More than 20 blocks with errors, less those without, make it search again. Errors are only found, not corrected.
- Group 0 brings the station's name in 4 segments, groups 2A and 2B the radio text in 16 segments of 4 or 2 characters. Each segment, and the station's code, counts only once it has come twice in a row the same, so that a rare error that the check bits miss never shows. A new code means another station, and everything else is forgotten.
- The station toggles a flag with each new radio text. The old text stays until the new one is complete: every segment up to its end, a carriage return, or all 16.
- The characters are those of RDS's table in IEC 62106, which `dsp::RdsToUtf8` converts. Those it doesn't define become spaces.
- Retuning by any amount, a switch of mode and the end of a run forget all of it. While a run goes on, the radio's status holds what has come so far. The radio's window shows "RDS · name · text" under the meter, broken into lines where needed, and a bookmark of the radio proposes the station's name.

## MetOp AHRPT

The signal of the Metop satellites at 1701.3 MHz: 2.33 million symbols of QPSK in a second, in frames of 1024 bytes. What is known of it is in [metop-ahrpt-stream.md](metop-ahrpt-stream.md). Why the decoder works like this, how it performs, and what else was tried is in [the postmortem](ahrpt-postmortem.md), and how it became three times as fast in [that of its optimization](ahrpt-optim-postmortem.md).

`MetopAhrptChain` makes frames of one run of the DSP stream:

```
DSP stream -> module's thread: DownConverter to 14/3 MS/s, fills windows
                 |  window 0, 2, 4, ...  -> queue -> decode thread 1: MetopAhrptDecoder
                 |  window 1, 3, 5, ...  -> queue -> decode thread 2: MetopAhrptDecoder
                 +<- the windows in their order: frames, SNR, symbols
```

- **Windows** have 33 frames, 77 ms, of which 27 are new. The outer 3 frames at each end only help with those between them, and belong to the windows before and after. So a window has nothing in common with the others, and there is no lock that a fade or a lost sample could end.
- **The module's thread** needs only a few percent of a core at a steady pace. It hands the windows out in turns, and collects them in the same order: each has a flag that says when it is done. `MetopAhrptFrameRow` keeps each frame once, whichever of two windows had it, or both.
- **If the decode threads are too late,** 10 windows are waiting for them or being decoded, more than half a second. The next one is thrown away, which `Health()` counts like the lost blocks of a queue. Nothing waits.
- **At the end of a run,** what is still in the windows is decoded, and the module's thread waits for it. The decode threads (`MetopAhrptDecodeThreads`) stay for the next run: `rtkit` raises the priority of at most 25 threads in 20 seconds, and with new ones for each run, pressing Play often would use that up for the whole app.
- **Lost frames** are counted between two good ones: the distance of their places, with the samples that the source says are missing, divided by the length of a frame as it was measured. The place in the puncturing tells the number modulo 3 too. So with samples lost that nobody knows of, as with the HackRF, it is right up to about three frames. The RTL-SDR reports a loss 0.75 s too late. If nothing seems to be missing where a report comes, it counts only for what the markers haven't shown shortly before. What the user jumps over in a file doesn't count.
- A sample rate of 4 MS/s or more has the whole signal. With less, the edges are missing: the equalizer makes up for much of it, down to 2.4 MS/s.

`MetopAhrptDecoder` connects the blocks for [frames and symbols](#frames-and-symbols) and for [bits and frames](#bits-and-frames) with the numbers of this signal, for one window:

1. It moves the carrier to 0 Hz, applies the matched filter, and looks for the markers. If those of no stretch are clearly better than the best places in noise, it tries the next candidate for the carrier. It takes at least three markers, as an impulse can look like one. Without any, there is no signal, and nothing is decoded. Mostly there isn't even a candidate then, so waiting for the satellite takes little CPU.
2. It reads each stretch on its own timing, learns the equalizer from the window itself, and follows the phase. The SNR comes from the markers alone, as their symbols are known.
3. It decodes each frame from its marker to the next one, and those across a break from both sides. A frame that fails is tried once more as if a sample were missing in it, unless it has so many wrong bits that this is hopeless, and the noise explains them.
4. A good frame also has the right version in its header. Nothing else in it is looked at.

`MetopAhrptProcessor` connects the chain to the stream, the settings and the file, and `MetopAhrptMeter` makes the readings for the window:

- **The SNR** is the average of half a second, the bit errors and the corrected bytes that of a second. The bit errors are those on the channel: each good frame is encoded again and compared with what was received.
- **The history** has a point for every second, 15 minutes at most: the SNR, and the shares of the frames that arrived and that were lost. It begins with the first good frame, so an hour of waiting for the satellite takes no room in it.
- **The file** begins with the first good frame after REC and has only good frames, one after the other. Received and lost frames are counted from there on, so both belong to the file. A dropout counts once the signal is back.
- **The SDR is locked** from REC on, also while the decoder waits for the signal, so that nothing interrupts the pass. The decoder's own frequency is then fixed too.
- **The span** may be narrower than the signal, or not have it in the middle. The decoder runs all the same. Only when it receives nothing does the window say that the span is too narrow.

At 4.5 dB, 98 % of the frames arrive, and at 5 dB nearly all. On a Core i5-1035G1, a laptop's, the decode threads take 20 % of a core with a good signal, about twice as much with a weak one with lost samples, and 2 % without a signal.

## Audio

All radios are mixed into one output. A radio's volume is its level in the mix. Muting it doesn't affect its recording.

Everything is 48 kHz stereo in 32-bit float, up to the sound card. SDL opens the system's default output, and follows it when the user picks another one. Without a sound card everything else still works.

The SDR and the sound card run on separate clocks that never match exactly, so each radio has a queue of 250 ms that is kept half full:

- A resampler in front of the queue stretches or shortens the audio. It follows the average level over about 50 seconds, because a quick change could be heard as a wobbling pitch. It settles at the difference of the two clocks, usually below 0.02%, and never goes beyond 0.5%.
- Recordings are taken before it, so they keep the exact sample rate.
- The audio is heard 125 ms later than it is demodulated. The queue has to bridge a USB transfer, which lasts up to 65 ms, and threads that wake up late.
- It begins with as much silence as it takes to be half full. The same happens after it ran dry: its last samples fade out over 5 ms, and the first ones after the silence fade in over 5 ms. Each thread counts only its own: the blocks written, and how many there were when the queue ran dry. So a block that comes just as it runs dry isn't left waiting.
- If it is full, because the sound card stalled, new audio is dropped until it is half full again: one hole, and not one in every block.
- Changes of the volume fade over 5 ms, so that they don't click. A radio that is closed fades out for good, whatever its thread still sets.

## Filters and rates

The blocks that nearly all of the DSP's time goes into. Radios, the front-end, the recorder's slice, RDS and the audio output share them.

### Decimation

`dsp::Decimator` divides the rate by a power of two and can move a frequency to 0 Hz on the way. It goes down in steps, and does as much as possible in the first one, as only that one sees every sample:

1. A `dsp::DecimationFilter` divides by 8, 4 or 2 at once, as long as the band that is kept is narrow, up to 15% of the new rate on each side.
2. A `dsp::HalfbandDecimator` for each of the last halvings, whose filter has to be steep. Half of its coefficients are zero.

- **Free gaps:** if 8 MS/s become 1 MS/s, only the bands around 1, 2, 3 and 4 MHz fold onto the band that is kept. A `DecimationFilter` suppresses just these, by 84 dB, and what lies between them is removed by a later step. It never amplifies there. That takes 36 coefficients rather than 60. `dsp::DesignDecimation()` finds the shortest filter by least squares.
- **The shift is in the first filter:** its coefficients are turned instead of the samples, and a `dsp::FrequencyShifter` turns only the results, at the low rate.

### Filters

`dsp::FirFilter` has complex coefficients, or real ones that are symmetric, which take less than half of the time. None of its forms delays the signal by more than the filter itself.

- With 100 coefficients or more, it is a `dsp::FastConvolver`, which multiplies spectra. It cuts the filter into at most 12 blocks. The newest samples, which don't fill a block yet, are transformed again at each call, so nothing has to wait for them.
- `dsp::Fft` is a Stockham FFT of radix 4 for powers of two from 16 on, and three times such a power from 48 on. Neither of its directions divides by the size.

### Resampler

`dsp::Resampler` changes the rate by any ratio. It is a windowed sinc filter, stored for 128 positions between two samples, with linear interpolation between them. Everything that would be folded onto the passband is at least 80 dB down, or as much as the caller asks for: MetOp AHRPT needs only 60 dB, with a shorter filter. The position is an integer with 44 bits after the point, so it never drifts.

### Speed

Rules that these blocks follow, and that a new one should too:

- At least 8 sums or results side by side. An FMA takes 5 cycles, but the CPU can begin two in each cycle, so a single sum leaves nine of ten unused.
- As few passes over the samples and as few stores as possible at the full rate.
- **Loads that cross a page of 4 KB are slow:** about 36 cycles on Haswell. A filter reads each sample many times from places that aren't aligned, so its samples lie in a buffer of one page (`base::kPageSize`), and it works in pieces of a few hundred.
- Distances and factors that are known when compiling, as template parameters: up to a third faster than as variables.
- `std::copy_n` for complex samples: with GCC 13, `std::ranges::copy` from a `std::span<const std::complex<float>>` moves them one float at a time.

## Frames and symbols

Blocks of `dsp/` for signals that are sent in frames, each with the same marker at its beginning. They work on a whole window of the signal at once, with two samples for each symbol, and without any lock: there is none that a fade or a lost sample could end. What differs from signal to signal is a parameter.

- `dsp::DesignRootRaisedCosine()` is the matched filter. `dsp::PowerNormalizer` then takes the fades out, with the average power around each sample. It calculates the gain for the start of every block, with a line in between.
- `dsp::CarrierSearch` finds the frequency of the suppressed carrier of BPSK or QPSK, from the strongest line in the signal's second or fourth power. It adds up short spectra, so it also finds a signal that is there for only a part of the window. As a spur has such a line too, it returns up to three candidates, but only those that stand out from the noise. After the power is taken, a short filter halves the rate: only the middle of the spectrum is needed, and without the filter, short signals would be missed. Samples with more than 9 times the average power are limited to that, so an impulse can't hide the signal.
- `dsp::MarkerCorrelator` tells for each place how much more likely a marker is there than other data, whatever its phase. With a punctured code, the marker looks different depending on where in the puncturing it begins, so there can be several patterns. It adds up integers of 16 bits, which is exact enough.
- `dsp::MarkerPath` finds the most likely row of markers by dynamic programming: from one frame to the next, the marker can stay where it is expected, slide by one sample, or jump anywhere if samples were lost. It then cuts the row into stretches between which samples are missing, and fits one line to each, all with the same slope: the sender's clock. A stretch ends where the signal does, as the best places in noise can lie on the same line for a while. So the place of every frame is known to a fraction of a sample, and also how many samples are missing between two stretches.
- `dsp::Interpolator` reads the signal at any evenly spaced places, such as those of a stretch's symbols. The step is nearly a whole number of samples, so the same one of its filters serves many places in a row, side by side.
- `dsp::SymbolEqualizer` filters it into symbols, and learns the filter by least squares: it brings the symbols closest to what was decided for them. A few rounds, each with the decisions of the one before, are enough, and all but the last can do with a part of the symbols. Those have to be blocks of neighbours: they all use the same samples, so learning from fewer of them saves little and costs frames. The filter makes up for the edges that a narrow span cuts off, and does nothing with a flat signal. The caller decides, so it works for any modulation.
- `dsp::PhaseTracker` follows what is left of the carrier in BPSK or QPSK, from blocks of symbols before and after each one. Where the signal breaks off, only those on one side count.

`imsdr_benchmark` measures each of them.

## Bits and frames

`bitstream/` has what comes after the symbols of a digital signal. It knows nothing of samples, and depends only on `base/`. Bits of data are packed into bytes, the first one highest. What differs from signal to signal is a parameter, and only the constructors allocate.

- `bitstream::ConvolutionalCode` encodes, 64 bits at once, and puts what was received of a punctured code into its places.
- `bitstream::ViterbiDecoder` works with soft decisions from −511 to 511 (`bitstream::SoftBits`) and K = 7. The state of the encoder can be known at either end, and so can any of the bits: then every path with another bit is impossible. The metrics have 16 bits. They are brought back to 0 every 32 bits, so a stretch can have any length. The way back through the decisions goes through four parts at once. Each begins a little beyond its end from any state, and is repeated where it didn't meet the next part's path.
- `bitstream::ReedSolomon` corrects errors and erasures in codewords of 255 bytes, in any field and basis. All syndromes are calculated side by side.
- `bitstream::Randomizer` has the sequence that is added to the data.
- `bitstream::BrokenFrameDecoder` decodes frames of which bits are missing at one place, as after lost samples. It gets the soft bits twice, once with the timing and the phase from before the place and once with those from after it. The place itself isn't known: it is where the best path changes from one to the other. If the frame can't be corrected then, other places are tried all over it. With whole bytes missing close to a marker, a frame can be taken for the same one with its bytes rotated, which is made of valid codewords too. So such a frame is compared with its rotated forms, in the bits in which they differ, and doesn't count unless one of them is clearly right.
- `bitstream::CcsdsFrameDecoder` puts them together for one frame of CCSDS between two sync markers. If only some of its codewords can be corrected, their bytes are certain, and the Viterbi decoder runs again with them, up to 6 times. A frame counts only if both markers are there, if it fits what was received nearly as well as the best path when it is encoded again, if at most 24 bytes are missing in a codeword, and if its bits don't repeat: much else is a valid codeword too, such as a frame that is shifted or upside down.

Every routine is compared with its reference bit by bit. On a Core i5-1035G1, Viterbi takes 54 µs for 1024 bytes, Reed-Solomon 1 to 3 µs for a codeword, and a whole frame with four of them 71 µs.

## Saved state

- JSON, read and written with Glaze, for module state, bookmarks and SigMF metadata.
- Each module's state is a plain struct with default values, which Glaze maps to JSON without extra code. Enums are stored by name.
- A missing field keeps its default and an unknown field is ignored, so files from older and newer versions load. Each state has a version number for changes that this doesn't cover.
- Never reuse a field name. When a setting changes its type, unit or meaning, add a new field and let the old one be ignored.
- Enum names are fixed once released. An unknown name is an error, so the whole module would fall back to its defaults.
- A file that can't be parsed never stops the app: the module falls back to its defaults.
- Numbers from a file are limited like those from the UI: by the module's `SetSettings()`, by `Sidebar::SetState()`, `DisplaySettings::Validate()` and so on.
- Each device has its own settings, stored by serial number. The PPM correction of one HackRF is wrong for another.

### The session

`session.json` holds what ImSDR remembers from one start to the next. `app::SessionFile` reads it before the window is made, and writes it once, when the user quits and before anything is closed. It has three parts:

- **The window** (`platform::WindowState`): its size at 1x scale, while it isn't maximised, and whether it is. The system decides where it goes.
- **The view** (`ui::ViewState`): theme, spectrum and waterfall settings, level range, frame cap, the split between spectrum and waterfall, and the sidebar with its width and which windows are open. The palette is stored by name. Zoom and scroll positions aren't kept.
- **The receiver** (`engine::Receiver::SaveState()`): the active source, the settings of all sources that were ever used except the Bias-T, the SDR's tuner frequency, the converter, the user's own presets for converters, the offset lock, the demodulators, for each kind of demodulator the state of the one that was removed last (`demodulatorDefaults`), and the recorder. The player's file is in its settings. Neither receiving nor recording starts by itself.
- **The Bias-T is never stored**, of any SDR. Its voltage could damage an antenna that shorts DC, which may have been connected since it was last on. So every SDR begins with it off, also when it becomes the active source again during a session.

The states of the view, the receiver and each module are embedded as they are, and so are the presets. They are parsed one by one. So one that is damaged, or of a newer version, loses only itself. ImSDR then says on stderr what it couldn't read, and keeps a copy as `session.json.broken`, because the next session replaces the file. A source that isn't there today, such as a HackRF that isn't plugged in, keeps its settings in the session, and the first SDR that is there takes its place, or else the player.

At the first start, and when the receiver's part can't be read, there is one radio. A file named on the command line replaces the session's source.

### Bookmarks

`engine::BookmarkStore` keeps all bookmarks of the user in a file of their own, `bookmarks.json`, and replaces it with every change. So a crash loses none, and a damaged session can't take them along. There are two kinds:

- **Signals**, for the spectrum, in the order in which they were added: a demodulator, a slice or only the centre frequency ("Baseband"), each with its name, a description for the list such as "Radio · WFM", its band and the part of the module's state that belongs to the signal.
- **Places in recordings**, for the player, kept by the path of the recording and in the order of time. A place is a fraction of the recording's length, so it stays right if the user corrects the sample rate. The recordings themselves aren't changed.

Each bookmark is parsed on its own, as in the session. One that can't be read is left out and told on stderr, and the file is copied to `bookmarks.json.broken`, because the next change replaces it. If the file can't be written, the status bar says so until a change is saved.

## Files on disk

- App state: `$XDG_CONFIG_HOME/imsdr/`, by default `~/.config/imsdr/`, which `platform::ConfigFolder()` knows. `session.json` and `bookmarks.json` are replaced through a second file (`io::ReplaceOwnFile()`), so they are never half written. They are indented by 4 spaces, for people to read and edit with ImSDR closed: `modules::SettingsToFileJson()` indents the whole document, also the embedded states, and `SettingsFromFileJson()` minifies them again when reading
- Default folders for recordings: `~/ImSDR/Recordings` for the demodulators and `~/ImSDR/Baseband` for the baseband recorder, each made when the first recording in it begins. `platform::DefaultRecordingFolder()` and `platform::DefaultBasebandFolder()` have them, with the home folder that SDL gives
- `cmake --install` puts the binary in `bin/`, the launcher's entry `data/imsdr.desktop` in `share/applications/` and the icon `data/imsdr.svg` in `share/icons/hicolor/scalable/apps/`. The entry finds the window by its class, `imsdr`, the app id that `platform::Window` gives SDL.
- The window's own icon is drawn by `platform::RenderAppIcon` from the same strokes as the SVG, so no image library is needed; a test keeps the two the same. X11 gets it at 64 px, which the window manager scales, Wayland at 16 to 128 px to choose from.
