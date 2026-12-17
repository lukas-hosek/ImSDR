# Architecture

The engineering side of the ImSDR design, condensed from the notes on the [design canvas](https://claude.ai/artifact/2fVgqepxZ9UqzaCMDPEhWG) as of 17 December 2026. UI layout and behaviour stay on the canvas. Nothing here is implemented yet.

## Modules

- **IQ sources**: HackRF and the baseband player first; RTL-SDR and Airspy later. Exactly one is active, and its settings fill the SDR window.
- **Demodulators**: zero or more instances, added and removed at runtime. Radio first (WFM, NFM, AM, USB, LSB, CW); LRPT, HRPT and LRIT/HRIT later. Each provides a window body, a settings popover, its band for the spectrum, a summary line and status items.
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
hardware buffer -> cf32 (LUT for 8-bit), un-mirror -> DC block -> half-band cascade ÷D -> DSP stream
```

- Decimation uses half-band FIRs, ÷2 each, with 70 to 80 dB of stopband. A plain sum-and-shift rejects aliases by only about 13 dB.
- With a converter whose LO is above the RF, the front-end swaps I and Q. This mirrors the spectrum and adds only a constant phase shift. Unlike flipping the sign of Q it is lossless in every integer format: `ci8` has −128 but no +128. Everything that reads the DSP stream gets an upright signal. The raw Record stream stays as received, and its blocks say that it is mirrored.
- Run the HackRF at 8 MS/s or more and decimate in software: its analog filters are poor at low rates.
- It runs on the CPU. If heavy DSP moves to the GPU, the whole front-end moves with it, so there is never a second conversion path.

## Threads

Every independent consumer of samples has its own thread and its own queue. A slow or stuck consumer loses its own blocks and affects nobody else.

```
USB thread --+-- raw --------------> recorder -> disk thread
(copy only)  +-> front-end --+-----> recorder (slice or decimated)
                             +-----> radio 1 -> audio ring -> SDL audio
                             +-----> AHRPT -> own decode/write threads
                             +-----> spectrum (skips if late)
HackRF control thread: tuning, gain, loss counter
Main thread: UI, spectrum FFT, drawing
```

| Thread | Work | Priority |
|---|---|---|
| USB (libhackrf's own) | Copies the transfer into a block and queues it, nothing else | Realtime |
| Front-end | Conversion, DC block, decimation; publishes the DSP stream | Raised |
| One per demodulator | Its whole chain, up to the audio ring | Raised |
| Recorder | Slice extraction and format conversion | Raised |
| Disk, one per open file | `write()` only | Normal |
| Device control | All calls that configure the hardware | Normal |
| SDL audio | Mixes the audio rings | Set by SDL |
| Main | UI, spectrum FFT, drawing | Normal |

1. **Never wait for a consumer.** A push to a full queue fails at once and only that consumer misses the block.
2. **Each consumer brings its own memory.** Adding one adds its blocks to the pool, so a stuck one can't use up the blocks the others need.
3. **No locks, allocation or file access** in the USB, front-end and demodulator threads.
4. **Priorities are a bonus.** If the system refuses them, everything still runs with less margin. Only the USB thread is realtime, because the system kills a realtime thread that runs too long without sleeping.

- A full-span recording without decimation takes its blocks straight from the USB thread, so it doesn't depend on any DSP. Slice and decimated recordings need the front-end, because its output is what they record.
- libhackrf's control calls block, and are forbidden inside its callback. That is why they have a thread of their own.
- A heavy decoder may use more threads internally. Demodulated symbols are small, so it can buffer many seconds of them.
- The spectrum FFT runs on the main thread for now. Its code knows nothing about frames, so that it can move to its own thread later.

### Why these limits

Measured on the development PC (Ryzen 9 9950X3D), with a timer in place of a real HackRF:

| | Result |
|---|---|
| libhackrf's buffer: 4 transfers of 256 KiB | 26 ms at 20 MS/s |
| USB thread wake-up with all cores overloaded | Up to 11 ms; 0.01 ms with realtime priority |
| DSP thread wake-up, same load | Up to 37 ms; 3 ms with raised priority |
| One `write()` during a large file copy | Up to 166 ms |
| Mixing and decimating one radio at 20 MS/s | About 2.5% of a core |

## IQ blocks

- Blocks are reference-counted, shared by all consumers, and never changed after they are published. They come from a pool allocated in advance.
- Each consumer has a bounded queue:

| Queue | Depth | Memory at 20 MS/s |
|---|---|---|
| Recorder, raw | 4 s | 160 MB |
| Decoder | 1 s | 160 MB |
| Radio, spectrum | 0.25 s each | 40 MB each |

- A jump in the running sample count tells a consumer that it missed blocks, and how many samples.
- A gap in a recording starts a new SigMF capture segment whose `core:global_index` shows its length. The metadata file is written at the start of a recording, so the data stays usable after a crash.

## Module control

The UI never calls into a running module. It sets the state the module should have, and the module's own thread applies it between two blocks. For a source, the device control thread applies the hardware settings.

## Signal processing code

- **CPU**: our own SIMD library in `dsp/`, with no external DSP dependency. The minimum CPU has AVX2 and FMA; there is no run-time choice of instruction set.
- `base/` has a small wrapper around the SIMD types. Algorithms use only that, never raw intrinsics.
- There are no scalar C++ versions. The reference implementations are written in Python with numpy, and tests compare the C++ output with them.
- **GPU**: our own FFT as a Vulkan compute shader. It does forward transforms of power-of-two sizes with the Stockham algorithm. Twiddle factors are precomputed, because Vulkan doesn't guarantee accurate `sin` and `cos`. Tests compare it with numpy.

## Spectrum timing

- The FFT runs on its own clock, the line rate. Each line updates the trace and feeds the waterfall.
- Every sample is used. A line is the average of all the FFTs since the previous line. Averages are taken over power, not dB.
- FFTs overlap by 75%, a constant in the code. The window fades out both ends of an FFT, so with less overlap some samples would hardly count.
- The Averaging setting (Off, 2, 4, 8) averages the trace over the last N lines. The waterfall always gets the single lines, so it doesn't smear.
- If the spectrum falls behind, it skips blocks and builds the line from what it got.
- Waterfall speed (1×, ½, ¼, ⅛) merges lines per row and keeps the strongest value.
- The frame cap limits drawing only. Its steps are whole divisors of the display's refresh rate; the default is vsync.

## Frequencies and tuning

- The UI shows RF everywhere. A converter only recalculates frequencies and never touches the hardware settings.

| Converter | RF |
|---|---|
| Down-converter, LO below RF | SDR + LO |
| Up-converter | SDR − LO |
| LO above RF | LO − SDR; the signal arrives mirrored and the front-end flips it back |

- Demodulators and the slice always stay inside the SDR span. Retuning the SDR clamps them. Tuning one past the edge with its dial retunes the SDR just enough; dragging it in the spectrum stops at the edge.
- Bookmarks store absolute RF and the module's state, and nothing about the converter. Applying one to a radio changes only what belongs to the signal; label, volume, mute and recording settings stay.

## Recording

- **Native tag**: bytes are written verbatim, except with a mirroring converter (see below). ci16 and cf32 are optional.
- **cf32 tag** (decimated or slice): ci16 by default, with ±1.0 at ±16384. cf32 when the effective bits exceed about 14, or when the user picks it.
- No dither and no noise shaping: the signal's own noise is well above one ci16 step.
- A sample rate or decimation change closes the file and opens a new one. A retune or a converter change becomes a new capture segment in the same file.
- Format: SigMF. FLAC and WAV/RF64 are optional extras.
- Only standard SigMF fields, no extension of our own. `core:frequency` is the RF centre, so the player needs no converter. Converter, gain and processing go into `core:description` as readable text.
- Every recording is upright. With a mirroring converter, the recorder swaps I and Q of raw samples as it writes them.
- Removing a module, stopping or quitting always flushes, writes the header or trailer, and closes the file.

## Failures

| Event | Behaviour |
|---|---|
| HackRF unplugged | Receiving stops and Play greys out. After replugging, Play works again but receiving doesn't restart by itself |
| No device at startup | The source picker starts on the baseband player |
| Dropped samples | Status bar readouts turn amber, see "Status bar" |
| Disk full | Recording stops, the REC key turns amber, the summary says so |
| File fails to open | The player shows the reason in place of the file name |

## Status bar

- **Buffer**: the fullest queue, not counting the spectrum.
- **Dropped**: how many times the HackRF, a demodulator or the recorder lost samples. It counts gaps, not samples, because the HackRF's firmware reports only how many gaps there were and the longest one. This needs USB API 1.06 or newer. Blocks skipped by the spectrum don't count.
- A tooltip breaks both down per module (plate P on the canvas).
- Each thread keeps its own atomic counters and the UI only reads them.

## Audio

All radios are mixed into one output. A radio's volume is its level in the mix. Muting it doesn't affect its recording.

The SDR and the sound card run on separate clocks that never match exactly. Each radio's final resampler adjusts its ratio very slightly to keep its audio ring half full. Recordings are taken before that adjustment, so they keep the exact sample rate.

## Saved state

- JSON, read and written with Glaze, for module state, bookmarks and SigMF metadata.
- Each module's state is a plain struct with default values, which Glaze maps to JSON without extra code. Enums are stored by name.
- A missing field keeps its default and an unknown field is ignored, so files from older and newer versions load. Each state has a version number for changes that this doesn't cover.
- Never reuse a field name. When a setting changes its type, unit or meaning, add a new field and let the old one be ignored.
- Enum names are fixed once released. An unknown name is an error, so the whole module would fall back to its defaults.
- A file that can't be parsed never stops the app: the module falls back to its defaults.

## Files on disk

- App state: `$XDG_CONFIG_HOME/imsdr/`, by default `~/.config/imsdr/`
- Default recording folder: `~/ImSDR/Recordings`
