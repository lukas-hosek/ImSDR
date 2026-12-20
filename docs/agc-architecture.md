# AGC in the radio's settings: architecture

Design: the canvas page "AGC in the radio's settings · proposal", plates AGC1 to AGC5 and their notes. Plan: [agc-plan.md](agc-plan.md).

The radio's window loses its AGC row. The cog's popover gets an AGC section in AM, USB, LSB and CW, after the mode's own section. Off, Slow and Fast become keys that set the rows below them. The rows are Hang (not in AM), Decay and Max gain, or a fixed Gain while the AGC is off. Each mode keeps its own AGC, Reset restores it, and bookmarks store it.

## DSP: `dsp::AutomaticGain`

What stays: the target of half the full scale, pieces of 48 samples (1 ms), the level as the highest peak of a piece, the audio delayed by 2 ms, and a gain that changes along a line within each piece. The audio stays delayed while the AGC is off, so turning it on or off never shifts the audio in time.

What changes:

| | Now | Then |
|---|---|---|
| Rise | `SetRecovery(seconds)`, 0 holds the gain | `SetDecay(seconds)`, always above 0 |
| Hang | none | `SetHang(seconds)`, 0 = none |
| Highest gain | `kMaxAutomaticGain`, 100 dB | `SetMaxGain(gain)`, linear |
| Off | holds the gain that it had | `SetFixedGain(std::optional<float> gain)`: a linear gain, or empty for automatic |
| Start, and after `Reset()` | a gain of 100, 40 dB | the same, but no more than the highest gain |

### What happens in each piece, while the AGC is on
- The piece's peak is at least the held level: the level becomes the peak, so the gain falls at once, and the hang starts again.
- Otherwise, while the hang lasts, the level stays.
- After the hang, the level decays with the time constant, `level · exp(−48 / (decay · 48000))` per piece, down to the peak of the piece at the lowest.
- The level never falls below `target / maxGain`, so the gain never rises above the highest gain.
- `wantedGain = target / max(last level, level)`, as now. The piece before comes out next, and the gain has to suit both.

While the AGC is off, the gain moves to the fixed gain within one piece and stays there. A strong signal can then clip, as the tooltip says. The level becomes the fixed gain's, `target / fixedGain`, so turned on again, the AGC falls at once to a stronger signal and rises with the decay to a weaker one's. Lowering the highest gain below the current gain takes effect in the next piece.

### What restarts the hang
The hang should hold the gain through the gaps between words and characters, and not through a real pause. Rule A is the classic one: only a piece at least as strong as the held level restarts the hang. Rule B also counts a piece within 6 dB of the held level.

A numpy prototype tried both on synthetic SSB speech. Each word had 2 to 4 syllables, each between 0 and 10 dB below the loudest, with gaps of 20 to 60 ms inside a word and pauses of 150 to 700 ms between words. The noise was 30 dB below the speech. The prototype measured two things:
- how far the gain rose during a pause, above its level during speech;
- how much it varied while someone spoke.

| Preset | No hang | Rule A | Rule B |
|---|---|---|---|
| SSB Slow: hang 500 ms, decay 1 s | 3.8 dB rise, 2.5 dB varies | 1.5 dB, 2.3 dB | 0.6 dB, 1.7 dB |
| SSB Fast: hang 200 ms, decay 0.2 s | | 19.0 dB, 3.0 dB | 14.8 dB, 2.9 dB |

**Decided: A.** B was chosen first, but the tests showed that a steady signal after a stronger one keeps restarting its hang, so its gain stays up to 6 dB too low until a pause. A variant of B that fixes this was offered too; the classic rule is simpler, and its pauses are only about 1 dB louder.

## Settings

In `RadioSettings.hpp`:

```cpp
// The automatic gain of AM, SSB and CW
struct AgcSettings
{
	bool isOn = true;
	double hang = 0;      // seconds, one of kAgcHangs, 0 = none; always 0 in AM
	double decay = 1;     // seconds, a time constant, one of kAgcDecays
	float maxGain = 100;  // dB, 20 to 100
	float fixedGain = 40; // dB, 0 to 100, while it is off
};
```

- `AmSettings`, `SsbSettings` and `CwSettings` each get an `AgcSettings agc`. Its defaults are the mode's default preset: AM and SSB Slow, CW Fast. `ModeSettings` loses `agc`, so WFM and NFM have no AGC at all.
- `AgcSpeed { Off, Slow, Fast }` stays, for the keys. One table holds each mode's presets, and the defaults come from it:

  | Mode | Slow | Fast | Default |
  |---|---|---|---|
  | AM | hang 0, decay 1 s | hang 0, decay 0.2 s | Slow |
  | USB, LSB | hang 500 ms, decay 1 s | hang 200 ms, decay 0.2 s | Slow |
  | CW | hang 300 ms, decay 0.5 s | hang 100 ms, decay 0.1 s | Fast |

- `kAgcHangs`, in seconds: 0, 0.05, 0.1, 0.15, 0.2, 0.25, 0.3, 0.4, 0.5, 0.75, 1, 1.5, 2.
- `kAgcDecays`, in seconds: 0.05, 0.1, 0.2, 0.3, 0.5, 0.75, 1, 1.5, 2, 3, 5.
- `CurrentAgc(settings)`: the current mode's `AgcSettings`, or null in WFM and NFM.
- `AgcSpeedOf(mode, agc)`: the key that is lit, if any. Off is lit while the AGC is off. Slow or Fast is lit while the AGC is on and its hang and decay are the preset's, as a Filter key is lit only while the width is its own.
- `SetAgcSpeed(mode, agc, speed)`: Off turns the AGC off and keeps the rest. Slow and Fast turn it on and set the preset's hang and decay. Max gain and the fixed gain stay as they are.
- `LimitRadioSettings` puts the hang and the decay on the nearest stop, and the two gains on whole dB within their ranges. It sets AM's hang to 0.
- `ResetCurrentMode` already sets the whole mode struct to its defaults, the AGC included.

### Files
In JSON the AGC is `"am": {"agc": {"isOn": true, "hang": 0, "decay": 1, "maxGain": 100, "fixedGain": 40}}`, and the same in `ssb` and `cw`. The old `"common": {"agc": "Slow"}` is then a key that `common` doesn't know. Glaze ignores it, so old sessions and bookmarks load with each mode's default AGC, with no code for them. The proposal's note said instead that an old Off would come back as the fixed 40 dB; that note needs correcting.

A bookmark stores the radio's whole settings, apart from the label, the volume and the recording. So the AGC goes into it with no change to `RadioModule`.

## Radio chain
`RadioChain::Apply()` passes the current mode's AGC to `_gain`:
- the hang and the decay;
- `DbToAmplitude(maxGain)`;
- the fixed gain as an amplitude while the AGC is off, or empty while it is on.

`GetRecovery()` goes away. A change takes effect between two blocks, as now. A switch of mode resets the gain, as now.

## Panel
- `RadioPanel::DrawBody()` loses `DrawAutomaticGain()`. The window then has four rows in every mode: Mode, Filter, Squelch and Volume, followed by the meter and RDS.
- `RadioPanel::DrawSettings()` gets `DrawAutomaticGainSettings()`, after `DrawModeSettings()` and its rule, in AM, USB, LSB and CW only. It draws:
  - the section heading "AGC";
  - Speed: an `_agcKeys` `KeyGroup` in a `Form::KeyRow`, with each key's tooltip naming its preset ("Hang 500 ms, decay 1 s") and `Form::Info` holding the mode's tip from the plate;
  - while the AGC is on, Hang (not in AM), Decay and Max gain;
  - while it is off, Gain.
- Every slider is a `bevel::StopSlider` with the tooltip from the plate:
  - Hang and Decay have the stops above;
  - Max gain has 81, for 20 to 100 dB;
  - Gain has 101, for 0 to 100 dB.
- The texts: "off", "50 ms", "1.5 s", "0.2 s", "100 dB". Reset's tooltip says "its AGC too".
- The heights the popover needs follow from the rows, as for the mode sections now.

## Tests
- **DSP:** `tests/reference/radio.py`'s `automatic_gain` gets hang, decay, the highest gain and the fixed gain. `imsdr_dsp_tool automatic_gain` gets the same arguments, and can switch the settings once in the middle of the signal. `test_radio.py` compares the two over:
  - the presets of all modes;
  - a low highest gain;
  - the fixed gain;
  - a switch from automatic to fixed and back;
  - a reset.

  It also checks the behaviour directly:
  - the gain holds for the hang after a step down, then rises with the time constant;
  - a slightly weaker signal gets its own gain after the hang;
  - noise alone rises to the highest gain, and no further;
  - a fixed gain multiplies exactly.
- **Settings:** in `RadioTest`:
  - a round trip of every mode's AGC through JSON;
  - a bookmark carries the AGC, and leaves the label and volume as they are;
  - a file with the old `common.agc` loads with the defaults;
  - `LimitRadioSettings` snaps the values;
  - `AgcSpeedOf` and `SetAgcSpeed` work in each mode;
  - Reset restores the AGC.
- **Chain:** a chain test checks that a fixed gain of 20 dB is 20 dB louder than one of 0 dB. The allocation test also changes the new settings while it receives. The chain tests in `test_radio.py` get their JSON in the new form. `imsdr_benchmark` measures the whole radio of each mode, the AGC included, and gets no entry of its own.
- **Panel:** in `RadioPanelTest`:
  - the window has four rows in every mode;
  - the AGC section is there only in AM, USB, LSB and CW, with Hang only in USB, LSB and CW;
  - the keys set the presets, and a slider moved by hand turns the lit key off;
  - Off shows Gain;
  - Reset brings back the defaults, CW's Fast included.

  Then a check with `gui-test` against the plates AGC1 to AGC5, with `design-sync`, at 1x.
- **Long run:** `change_radio()` loses its AGC action, and the volume moves up a row. `change_radio_settings()` gets an AGC action. Below the mode's section, the popover's rows now move with the AGC section, which depends on the mode and on whether the AGC is off. The app saves its session only when it quits, and bookmarks change the mode, so `user.py` first clicks a mode key in the window and a Speed key in the popover, and computes the rows from those.
