# Architecture

The engineering side of the ImSDR design, condensed from the notes on the [design canvas](https://claude.ai/artifact/2fVgqepxZ9UqzaCMDPEhWG) as of 17 December 2026. UI layout and behaviour stay on the canvas. Nothing here is implemented yet.

## Modules

- **IQ sources**: HackRF and the baseband player first; RTL-SDR and Airspy later. Exactly one is active, and its settings fill the SDR window.
- **Demodulators**: zero or more instances, added and removed at runtime. Radio first (WFM, NFM, AM, USB, LSB, CW); LRPT, HRPT and LRIT/HRIT later. Each provides a window body, a settings popover, a spectrum overlay, a summary line and status items.
- **Baseband recorder**: records the full span, or a slice that is tuned like a demodulator.

Demodulators, the recorder and the source share one API: serialize and deserialize to JSON everything their UI can set, and propose a bookmark name. The same JSON stores bookmarks and restores the session.

## Two streams per source

Nothing outside a source sees anything but these two streams.

| | DSP stream | Record stream |
|---|---|---|
| Format | Always cf32, ±1.0 = ADC full scale | Native type, or cf32 |
| Content | Converted, DC-blocked, decimated | Decimation off: the hardware bytes as received. Decimation on: the same buffer as the DSP stream |
| Used by | FFT and waterfall, demodulators, slice recording | Full-span recording |

Each block carries its sample rate, RF centre frequency, a running sample count, and flags for dropped samples and a retune inside the block.

The Record stream also carries a format tag, an effective-bits hint (about 8 + ½·log2 D for an 8-bit source decimated by D) and a processing note. The recorder decides everything from those three.

### Front-end

```
hardware buffer -> cf32 (LUT for 8-bit) -> DC block -> half-band cascade ÷D -> DSP stream
```

- Decimation uses half-band FIRs, ÷2 each, with 70 to 80 dB of stopband. A plain sum-and-shift rejects aliases by only about 13 dB.
- Run the HackRF at 8 MS/s or more and decimate in software: its analog filters are poor at low rates.
- It runs on the CPU. If heavy DSP moves to the GPU, the whole front-end moves with it, so there is never a second conversion path.

## Spectrum timing

- The FFT runs on its own clock, the line rate. Each line updates the trace and feeds the waterfall.
- Waterfall speed (1×, ½, ¼, ⅛) merges lines per row and keeps the strongest value.
- The frame cap limits drawing only. Its steps are whole divisors of the display's refresh rate; the default is vsync.

## Frequencies and tuning

- The UI shows RF everywhere. A converter only recalculates frequencies and never touches the hardware settings.

| Converter | RF |
|---|---|
| Down-converter, LO below RF | SDR + LO |
| Up-converter | SDR − LO |
| LO above RF | LO − SDR; the spectrum is mirrored, so flip the FFT and swap USB and LSB |

- Demodulators and the slice always stay inside the SDR span. Retuning the SDR clamps them. Tuning one past the edge with its dial retunes the SDR just enough; dragging it in the spectrum stops at the edge.
- Bookmarks store absolute RF and the module's state, and nothing about the converter.

## Recording

- **Native tag**: bytes are written verbatim. ci16 and cf32 are optional.
- **cf32 tag** (decimated or slice): ci16 by default, with ±1.0 at ±16384. cf32 when the effective bits exceed about 14, or when the user picks it.
- No dither and no noise shaping: the signal's own noise is well above one ci16 step.
- A sample rate or decimation change closes the file and opens a new one. A retune becomes a new capture segment in the same file.
- Format: SigMF. FLAC and WAV/RF64 are optional extras.
- Removing a module, stopping or quitting always flushes, writes the header or trailer, and closes the file.

## Failures

| Event | Behaviour |
|---|---|
| HackRF unplugged | Receiving stops and Play greys out. After replugging, Play works again but receiving doesn't restart by itself |
| No device at startup | The source picker starts on the baseband player |
| Dropped samples | Status bar readouts turn amber |
| Disk full | Recording stops, the REC key turns amber, the summary says so |
| File fails to open | The player shows the reason in place of the file name |

## Audio

All radios are mixed into one output. A radio's volume is its level in the mix. Muting it doesn't affect its recording.

## Files on disk

- App state: `$XDG_CONFIG_HOME/imsdr/`, by default `~/.config/imsdr/`
- Default recording folder: `~/ImSDR/Recordings`
