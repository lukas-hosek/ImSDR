# Images of the Airspy R2 in the FM band

Measured in the night of 2026-12-22 with your Airspy R2 (firmware 1.0.0-rc10-6) at 10 MS/s, and the HackRF as a second receiver. Nothing in ImSDR's source was changed; the fix below was built and tested in a separate copy.

**Since then,** on the same day: the fix of the conversion, the ADC meter that ends at −3.6 dBFS and the new default, Sensitive 10, are in the code. So are the choice of the filter, with an automatic one, and the rates of 12 and 6 MS/s, see [architecture.md](architecture.md). Below, "today" and "default" mean the state before that.

## Result

You were partly right. There are two separate causes, and which one you see depends on the gain:

| | 1. ImSDR's conversion | 2. The Airspy itself |
|---|---|---|
| **What happens** | I is limited at full scale, Q never is. That makes mirror images | Stations below the span are folded into it, because the tuner's filter lets them through |
| **When** | Only while the signal is already clipped inside the Airspy, which the ADC meter doesn't show | Always, at every gain |
| **Where the image of a station f appears** | 2·centre − f | 2·(centre − 5 MHz) − f |
| **How strong** | 91.2 MHz: −36 dB, instead of −73 dB | 0.5 MHz below the span: −18 dB. 0.9 MHz: −39 dB. 5 MHz: still −50 dB |
| **What can be done** | Fixed completely by one changed line | Much reduced by a narrower filter in the tuner, which costs the lowest 0.75 to 1.3 MHz of the span |

- **At the settings in your saved session** (Sensitive 12, centre 102.258 MHz), all images that I identified are of the second kind. The conversion adds none there.
- **At the default level, Sensitive 14,** both kinds appear when the strong 88.2 MHz is in the span.
- I don't know at which settings you saw the images. [How to tell them apart](#how-to-tell-them-apart) is below.

## 1. ImSDR's conversion

### The hidden clipping

Something behind the tuner's VGA clips at about ±1360 of the converter's 2047 steps. That is **−3.6 dBFS** (at the highest gain levels up to −2.7), so the ADC meter never gets to the top, however hard the signal is clipped. With the LNA and the mixer at a fixed gain, the peak rises with the VGA up to step 3 and then stays there:

| VGA step | 0 | 1 | 2 | 3 | 4 | 5 | 6 to 15 |
|---|---|---|---|---|---|---|---|
| Highest value | 435 | 641 | 949 | 1324 | 1345 | 1357 | 1360 to 1370 |

This is why no stage seemed to clip. At 92.033 MHz and Sensitive 14, 39 % of all samples are at that limit.

### What the conversion makes of it

`dsp::RealToIqConverter` only delays Q, but gets I from a filter. The filter turns a clipped signal, with its flat tops, into one with higher peaks than it had: 1.23 in this case, where 1.0 is the most that ci16 can hold. So I gets limited and Q doesn't, and a difference between I and Q is what makes mirror images.

Share of the I values that ImSDR limits (Q: 0 % everywhere):

| Preset and level | 92.033 MHz | 95.033 MHz | 102.258 MHz |
|---|---|---|---|
| Sensitive 12 | 0 % | 0 % | 0 % |
| Sensitive 13 | 0.02 % | 0 % | 0 % |
| **Sensitive 14 (default)** | **3.7 %** | 0 % | 0 % |
| Sensitive 15 | 6.6 % | 0.4 % | 0 % |
| Sensitive 17 | 6.9 % | 7.9 % | 6.7 % |
| Sensitive 21 | 7.0 % | 9.6 % | 11.2 % |

Linear behaves about the same. `imsdr_airspy_tool`, which uses the app's own source, shows it too: 3.3 % at 92.033 MHz.

Apart from that, the conversion is right. Where nothing is limited, its mirror images are the same as those of an ideal conversion of the same samples, in double precision.

### The fix

Give the result half the amplitude, in [RealToIqConverter.cpp:38](../src/dsp/RealToIqConverter.cpp#L38):

```diff
-	static constexpr std::array<float, base::Float8::kSize> kSigns = {1, 1, -1, -1, 1, 1, -1, -1};
+	static constexpr std::array<float, base::Float8::kSize> kSigns = {0.5f, 0.5f, -0.5f, -0.5f,
+		0.5f, 0.5f, -0.5f, -0.5f};
```

The same samples through both versions, centre 92.033 MHz, Sensitive 14:

| | Today | With the fix |
|---|---|---|
| I values limited | 4.9 % | 0 % |
| Mirror image of 88.2 MHz | −46 dB | −72 dB |
| Mirror image of 91.2 MHz | −36 dB | −73 dB |
| Mirror image of 92.6 MHz | −34 dB | −64 dB |
| Noise floor | −61.3 dBFS | −61.3 dBFS (same scale) |

- **Headroom:** the highest I or Q was 0.74 of the full scale, over both presets at levels 14 to 21 and the three centres.
- **Precision:** nothing is lost. The converter has 12 bits, and ci16 has 16.
- **Tests:** `test_front_end.py` passes in the copy, all 94 tests, once its numpy reference has the same factor and the test of a full-scale carrier expects −6 dB. The C++ suites `base`, `dsp`, `io`, `audio`, `modules`, `panels`, `engine` and `app` pass there too. I didn't run those of the GPU, the UI and the platform, or look at it in the app.
- **It doesn't undo the clipping in the Airspy.** That raises the noise floor at 92.033 MHz from −88 dBFS at Sensitive 12 to −61 dBFS at 14, and makes false signals of its own. Only less gain helps there.

**What changes for you:** everything from the Airspy is 6 dB lower in the spectrum, in the squelch and in new recordings. To avoid that, the stream could carry a scale that the front-end applies when it makes cf32 of ci16. That is more work, and raw recordings would be 6 dB lower all the same.

## 2. Folding in the Airspy

The Airspy samples an intermediate frequency of 0 to 10 MHz, and the lower edge of the span is at 10 MHz. What lies below the span is above 10 MHz there, and gets folded back unless the tuner's filter removes it first. No software can separate it afterwards.

88.2 MHz is about 8 dB stronger here than any other station, so its folded image shows even when it is far outside.

### Proof

I recorded with both receivers at once, and compared each suspected image with the real station as the HackRF heard it. A correlation of 1 means the same signal; chance gives 0.02 to 0.10. At your saved settings:

| Seen at | Is really | Level in 150 kHz | Correlation |
|---|---|---|---|
| 97.915 MHz | 96.6 MHz | −50 dBFS | 0.99 |
| 103.315 MHz | 91.2 MHz | −71 dBFS | 0.81 |
| 106.315 MHz | 88.2 MHz | −76 dBFS | 0.53 |
| 101.915 MHz | 92.6 MHz | −77 dBFS | 0.48 |

The noise in such a channel is at about −76 dBFS. These images are in the device's real samples, before ImSDR's conversion.

### A narrower filter

The firmware sets the tuner's filter to step 59 at 10 MS/s. `airspy_r820t_write()` of libairspy can choose another, with the tuner's register 10: 0xB4 is step 59, 0xB7 is 56, 0xB9 is 54 and 0xBB is 52. Level of a station, relative to the middle of the span:

| Step | 0.75 MHz inside the lower edge | 1.5 MHz inside | 0.5 MHz outside | 0.9 MHz outside | 1.7 MHz outside | 5 MHz outside | Ghosts* | Strongest ghost* |
|---|---|---|---|---|---|---|---|---|
| **59 (today)** | +2 dB | +2 dB | −18 dB | −39 dB | −43 dB | −50 dB | 27 | +37 dB |
| **56** | −3 dB | +2 dB | −41 dB | −44 dB | −55 dB | −52 dB | 15 | +21 dB |
| **54** | −18 dB | +2 dB | −46 dB | −60 dB | −48 dB | −55 dB | 12 | +19 dB |
| **52** | −52 dB | −5 dB | −60 dB | −50 dB | −47 dB | −57 dB | 9 | +16 dB |

\* Signals more than 5 dB above their surroundings that are there at one centre but not at others, over 9 centres from 96.7 to 105.5 MHz at Sensitive 12. The count includes a few real stations whose level varied, up to 7 per row.

The levels outside are those of 88.2 MHz, measured only where its image falls into an empty channel.

- With step 52, the image of 96.6 MHz at your settings falls from −50 to −79 dBFS.
- The gain is within about 1 MHz of the edge. Further out, every step lets −47 to −60 dB through, and a narrower one isn't better everywhere: 2.5 MHz outside, step 59 has −59 dB and the others −47 dB. So what remains is mostly 88.2 MHz.
- The setting stays when the frequency changes, and goes back to 59 at every start. So ImSDR has to set it once per start, and it leaves nothing behind in the device.

### Other ways

- **12 MS/s:** the firmware has this rate, but doesn't list it. In 10 s there was no sign of lost samples, but a finer check on the next day found bursts of garbage, 6 in 19 s, and fewer at 10 and 6 MS/s. They probably came from interference: the Airspy was on another USB port then (bus 1, port 9), with the cable close to the computer. On bus 3, port 10, there were none in 102 s at 10 MS/s and 67 s at 12, also after many changes of the rate. libairspy reports nothing of them. Without USB packing, 7 % of the samples are lost at this rate. It moves the worst folding out of a span of 10 MHz without giving up any of it. Signals from far outside fold in as strongly as before. It needs a resampler, or a span of 12 MHz with a bad edge of its own.
- **The tuner's own image** around its LO isn't a problem: below −85 dBFS. The firmware never calibrates it, but there is nothing to gain here.

## How to tell them apart

Tune the centre up by 100 kHz and look at the frequency at which the signal is shown:

- A real station keeps its frequency.
- An image moves up by 200 kHz, whichever kind it is. The two formulas in the table at the top tell which.
- If it goes away one or two gain levels lower, while real stations only get weaker, it came from clipping.

**Until something is changed:** keep the ADC peak below about −6 dBFS. Here that means at most Sensitive 12, or 11 with 88.2 MHz in the span. Choose the centre so that strong stations are inside the span, or well below it. Decimation 2 leaves the middle 5 MHz, which stations just below the span don't reach.

## What I recommend

1. **The fix of the conversion.** It is our bug, and one line, plus the comment in the header, the tests and `architecture.md`, which all say that a full-scale carrier has the amplitude 1.0. *Your decision:* are levels that are 6 dB lower all right, or should they stay as they are, with more work?
2. **An honest ADC meter:** let the Airspy's end at −3.6 dBFS, where it really clips. That is the first number in [AirspyPanel.hpp:62](../src/modules/sources/airspy/AirspyPanel.hpp#L62), 0.66 instead of 2047/2048.
3. **Filter step 56 at 10 MS/s.** It costs about the lowest 0.75 MHz, which `architecture.md` calls unreliable anyway. *Your decision:* always, or as a choice in the popover, with step 52 for places with strong stations?
4. **A lower default gain,** perhaps Sensitive 12. 14 is too much here, but this is one antenna in one place.
5. **Two corrections in `architecture.md`**, line 114. It says that 1 MHz outside the span "nothing is left", but it is about −40 dB, and −50 dB even at 5 MHz. It also calls the whole span at 2.5 MS/s clean, but a station 0.2 to 0.9 MHz outside folds in at −43 to −49 dB there.

## Limits of these measurements

- One device, one antenna and one night. Another Airspy's filter may differ by a step or so.
- The levels of real stations vary by 1 to 2 dB, and more in narrow channels.
- What clips behind the VGA, its own output or the input of the converter, can't be told from outside.
- The Bias-T was off all the time, and the HackRF only received.
