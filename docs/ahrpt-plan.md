# MetOp AHRPT: plan

Design: the canvas page "MetOp AHRPT · planned" and [ahrpt-architecture.md](ahrpt-architecture.md). The signal is described in [metop-ahrpt-stream.md](metop-ahrpt-stream.md).

**Progress:** 13 of 13 steps done.

The order is from the inside out: first the algorithm, checked against the prototype (1 to 5), then the module without UI (6 to 8), then what is seen (9 to 11), and at last everything together (12 and 13). Up to step 10, the app stays as it is.

"Never a wrong one" below means that a decoded frame is always one that was sent, byte by byte. A single wrong frame fails the test.

## Steps
- [x] **1. The library `bitstream/`,** with `ConvolutionalCode`, `ViterbiDecoder`, `ReedSolomon` and `Randomizer`. `codec.py` moves from the prototypes to `tests/reference/bitstream.py`. Nothing uses the library yet.
  *Tests:* `test_bitstream.py` against numpy, through `imsdr_dsp_tool`: every routine bit by bit, also with noise, unknown and known states at both ends, bits that are known already, erasures, and the code of LRPT, which has no puncturing. `test_bitstream`: as many errors and erasures as the code can correct, and more; millions of bits in one stretch; no allocation after the constructor. Lines in `imsdr_benchmark`: Viterbi at most 60 µs and the syndromes at most 2 µs, for a frame and a codeword.
  *Done:* all routines agree with the reference bit by bit, also with a code that isn't punctured and with the Reed-Solomon code of DVB. Viterbi takes 34 µs for a frame, and a whole codeword 1.1 µs without errors and 2.0 µs with 16. The prototype decodes the same frames with the new reference as before. Bits that are known already are certain now, in both, where the prototype only gave them a high weight. All earlier tests pass.
- [x] **2. `bitstream::CcsdsFrameDecoder`.** From the soft bits between two markers to a checked frame: the rounds with codewords that are certain, and all checks but that of the version field.
  *Tests:* against the reference, with the same frames and the same numbers of corrected bytes and wrong bits, from 3 to 8 dB. Each kind of invented frame that the prototype produced is refused: shifted, turned by 180°, repeating every 96 bits, too many erasures, and noise. Also with one codeword and another frame length. No allocation.
  *Done:* the same frames, corrected bytes and wrong bits as the reference in all cases, with 1, 4, 5 and 8 codewords, which also set the length of the frame, and with and without puncturing. All invented frames are refused. A frame takes 45 µs. A soft bit that was received must never be 0, as this stands for one that wasn't: rounding can make a 0, so whoever makes the soft bits has to avoid it. The prototype has its frame decoder from the reference now, and finds the same frames as before.
- [x] **3. Finding the signal, in `dsp/`:** `DesignRootRaisedCosine()`, `CarrierSearch`, `MarkerCorrelator` and `MarkerPath`. `anchors.py` moves to `tests/reference/metop_ahrpt.py`, and `channel.py` to `tests/signals/`. The prototypes that stay use them from there.
  *Tests:* against numpy, through `imsdr_dsp_tool`: correlations and likelihoods within 1e-4, the same path and the same stretches. With losses of 1 to 40,000 samples, a clock off by ±100 ppm, a carrier off by ±250 kHz, a signal in only a tenth of the window, and only noise. Each also with the numbers of LRPT. No allocation, and lines in the benchmark.
  *Done:* scores within 1e-4 of numpy, and the same path and the same stretches in all of these cases, also with random scores and random markers, for AHRPT and for LRPT. The places also agree with what was sent, to 0.35 samples. A window takes 3 ms, about 5 % of a core: 2.0 ms for the correlations, 0.8 ms for the carrier and 0.2 ms for the path. The prototypes that stay give the same numbers as before.
- [x] **4. From the signal to clean symbols, in `dsp/`:** `SymbolEqualizer` and `PhaseTracker`.
  *Tests:* against numpy: coefficients, symbols and phase within a tolerance, with a full span, as an RTL-SDR at 2.88 and 2.4 MS/s, with phase noise of 30 Hz, and with a break in the middle. The equalizer changes nothing with a full span. No allocation, and lines in the benchmark.
  *Done:* symbols and phase within 1e-4 of numpy, and the equalized symbols within 1e-3, in all of these cases, also for BPSK, other block sizes and other lengths of the filter. With a full span, the equalizer changes less than 1 % of the symbols' power. For a window, reading the symbols takes 0.4 ms, equalizing 0.5 ms, the phase 0.2 ms, and learning 1.0 ms and 0.2 ms more for each round.
- [x] **5. `MetopAhrptDecoder`,** in `modules/demods/metop_ahrpt/`: a whole window, with the frames that have a break, and the check of the version field. `imsdr_dsp_tool` decodes a file with it.
  *Tests:* `test_metop_ahrpt.py`, with at least 500 synthetic frames for each case, and never a wrong one:

  | Signal | At least |
  |---|---|
  | 4.5 dB; 5.0 dB | 97 %; 99.5 % |
  | 10 dB, a loss of 1, 5 or 100 samples every 8 frames | 97 % |
  | 10 dB, 1000 samples lost every 8 frames | 96 % |
  | 4.5 dB, 100 samples lost every 8 frames | 93 % |
  | Fades from 8 dB to 1 dB, with 100 samples lost every 8 frames | 1.5 points less than the prototype with the same signal |
  | RTL-SDR, 2.88 MS/s at 5 dB; 2.4 MS/s at 5.5 dB | 99 % |
  | RTL-SDR, 2.4 MS/s, 100 kHz beside the signal, 7 dB | 99 % |
  | Clock and carrier off by ±100 ppm, 5 dB | 99 % |
  | Noise, a carrier alone, silence | No frame |

  The SNR is right to 0.3 dB from 4 to 16 dB with a full span. The recorded pass, if the file is there: at most 0.05 % fewer frames than the 342,525 of the prototype, all 328,150 from 32 to 800 s, and each the same as there. The whole decoder goes into the benchmark: at most 25 % of a core with a good signal, and 40 % with a weak one, on a Ryzen 9 9950X3D.
  *Done:* all of these limits are met, with 570 frames for each case, no wrong frame, and none twice. (The review found wrong ones after all, with losses in certain places, see step 13.) Over 1344 frames each, the C++ decoder gets as many as the prototype within the statistical error, and mostly a few more. A minute of noise has no frame and no window with a signal, and neither had a quarter of an hour, tried by hand. The SNR is right to 0.1 dB from 4 to 10 dB. The recorded pass gives 342,485 frames, 40 fewer than the prototype, all from 32 s to 800 s that the prototype has, and each the same. A good signal takes 23 % of a core, and one at 4 dB takes 32 %, or 37 % with lost samples.
  A spur inside the signal costs nothing up to half of the signal's power. One as strong as the whole signal hides it.
- [x] **6. `MetopAhrptChain`:** the front-end, the windows, the two decode threads, the frames in order, and counting what was received and lost.
  *Tests:* `test_modules`, with a synthetic signal: the same frames in the same order as from one thread, whatever the size of the blocks. Each frame once, though two windows have it. Losses with a known and an unknown length, more than three frames too; a retune; a jump in a file; another sample rate. When the decode threads are held up, windows are thrown away, counted, and nothing waits. Closing while windows are being decoded. No allocation on any of the threads after the stream has started. With ThreadSanitizer and AddressSanitizer.
  *Done:* all of this, with every frame checked against those that were sent, and both sanitizers silent. `imsdr_dsp_tool` now decodes with the chain, so the synthetic signals and the recorded pass of step 5 test it too: the count of lost frames is right in all of them, also with fades and random losses. The jump in a file turned up a mistake of the algorithm: if exactly whole frames are missing, all markers lie on one line, and frames beside the gap were thrown away. Another place in the puncturing now counts as another line, in the reference too. The results of step 5 stay the same.
- [x] **7. CADU files.** `io::FileFormat::Cadu` with its writer, and recordings that count in units other than samples: here 1024 bytes, 427.25 times a second.
  *Tests:* `test_io` and `RecordingWriterTest`: the file has exactly the frames that were written, and time, size and name are right. A full disk, and a file that fails. All earlier tests of WAV and SigMF recordings pass unchanged.
  *Done:* a CADU file has the frames and nothing else, also when the disk fills up in the middle of one, tried on a real disk of 1 MB too. Time, size, name, the buffer of 4 s and the losses are right with frames of 1024 bytes. The writer of WAV had all that such a file needs, so both share it as `io::FrameFileWriter` now, and all earlier tests of recordings pass unchanged.
- [x] **8. The module:** `MetopAhrptProcessor` and `MetopAhrptModule`, with settings, recording and the readings of the window. `modules::Band` says which part of it has to stay inside the span, and bookmarks go by that too. The module isn't in the registry yet, so the app doesn't show it.
  *Tests:* `MetopAhrptTest`: REC before a signal, during one, and without one, which leaves no file. The file begins with the first good frame and ends with the last one. The source stops while it records. The SDR is locked from REC on. Thrown-away windows are in `Health()`. Settings survive saving, and damaged ones get their defaults.
  `test_engine`, with a band that needs ±1.1 MHz: at 2.4 MS/s, tuning by 100 kHz leaves the SDR, and further takes it along just as far as needed. The SDR's dial, a new rate and the offset lock; below 2.2 MHz; bookmarks near the edge of a file and of a locked span. The rules for radios and the slice stay as they are.
  *Done:* 19 tests in `test_modules` for the meter, the processor and the module, among them that the processor doesn't allocate while it receives, and 6 in `test_engine` for the span, the offset lock, bookmarks and the SDR lock. Both programs with both sanitizers too. The lists of frames in the files are complete and in order. New rules that turned up: a demodulator that records takes no bookmark, the frequency is fixed until the file is finished, and the history goes on after a new sample rate.
- [x] **9. The constellation on the GPU:** `gpu::Constellation` with its two shaders, `ui::ConstellationView`, and `IPanelHost::CreateConstellationView()`.
  *Tests:* `test_constellation.py` against numpy, through `imsdr_gpu_tool`, on the real GPU and on `llvmpipe`, with Vulkan's validation: dots at the edge and outside, the ages, sizes, scales and colours. `test_ui`: it is drawn again only for new symbols, another size or another theme. The time for one drawing goes into the benchmark's output.
  *Done:* 13 tests against numpy, on a GeForce RTX 5080 and on `llvmpipe`, without a word from the validation: no value is off by more than 1 of 255. The memory for the batches is also tested where it is used again while the GPU still draws. 2048 dots take 17 µs at 306 pixels and 39 µs at 612, and 0.2 and 0.3 ms on `llvmpipe`. NVIDIA's driver had been updated without a restart of the computer and found no GPU, so its tests ran with a copy of the libraries that fit the running kernel.
- [x] **10. The window and its settings:** `MetopAhrptPanel`, as on the plates `AhrptWindow`, `AhrptStates` and `PopAhrpt`. The module goes into the registry, so + offers it. The satellite for the folded sidebar, and bookmarks of this kind.
  *Tests:* `MetopAhrptPanelTest`, without a GPU: every state of `AhrptStates`, REC, folding, the cog's popover, the time and size beside the name at the narrowest sidebar with a scroll bar, and the graph after 15 minutes. `test_ui`: the menu of +, the key in the folded sidebar, saving and applying a bookmark. The app against the plates with the `gui-test` skill, whose SKILL.md gets the new window, and Vulkan's validation.
  *Done:* 12 tests of the window in `test_panels`, and the menu, the key of the folded sidebar and the header in `test_ui`; the bookmarks have theirs in `test_engine` since step 8. All of them with the address sanitizer too. The app beside the plates at 1x scale, with the recorded pass from before its first frame to after its last one: the places and sizes are the same, Vulkan's validation was silent. A name was missing that both the window and the dial above the spectrum can show, so a demodulator has a `Title()` now, and tags have numbers only where there are two of a kind.
- [x] **11. The band in the spectrum:** the strips and tags where the span cuts it, in the spectrum and the waterfall, as on `AhrptMain`, `AhrptWide` and `AhrptSpectrum`.
  *Tests:* `BandOverlayTest`: no strips with a wide span; both, or only one; the number of kHz; amber from 1.1 MHz on; their tooltips; zoomed in, a strip only where the end of the span is visible. A drag stops where the engine stops the band. Radios and the slice look as before. The app against the plates.
  *Done:* 7 tests in `test_ui`, one of them with the real engine behind the drag, and all earlier ones of the overlay unchanged. The strips and tags of app and plate are the same under a magnifier, to a pixel. Tried with 3 and 1.5 MHz of the recorded pass, in a dark and a light theme and at 2x scale, with a radio beside it, zoomed in, and with Vulkan's validation, which was silent. The tag beside an edge that is dragged was one pixel too high, and is as on its plate now.
- [x] **12. Everything together,** in the app.
  *Tests:*
  - The recorded pass, played and recorded with REC from before the signal to after it: the file has the same frames as in step 5, and "received" and "lost" agree with it.
  - SatDump, only run as a finished program, reads the file and makes pictures from it.
  - The HackRF at 20 MS/s for 10 minutes on whatever 1701.3 MHz has here, without the Bias-T: no sample lost, no window thrown away, no frame. The same at 2.4 MS/s with the RTL-SDR. CPU and GPU load with and without the decoder.
  - Two radios and a baseband recording beside the decoder, from the recorded pass.
  - All tests, also with both sanitizers.

  `tests/long_run` gets the new controls, and an action that adds the decoder, tunes it, records and removes it. architecture.md, interfaces.md and features.md are complete.
  *Done:*
  - The whole pass, played at its own pace and recorded: 342,503 frames in the file and under "received", 18 more than in step 5. The windows begin elsewhere, which matters only for the weakest frames. From 0:21 to 13:23, none of the prototype's frames is missing. "Lost" says 7,312. Together that is 349,815 frames from the first good one to the last, and the time between them has room for 349,814.5.
  - SatDump read the file without a complaint and made pictures of all instruments. That of the AVHRR has 4,776 lines, from Norway to the Sahara, without a gap.
  - The HackRF and the RTL-SDR weren't plugged in. Instead, the Airspy R2 received at 10 MS/s for 10 minutes, without the Bias-T: no sample lost, no window thrown away, no frame. And a signal of 8 dB at 20 MS/s was played in a loop for 10 minutes: 263,500 frames, all of them sent ones, and "lost" counted the 5 that the jumps back to the start had cut.
  - Two radios, the baseband and the decoder recorded together for two minutes: the baseband file is a copy of its source to the last bit, and the CADU file has 49,691 frames in a row.
  - The decoder takes 22 % of a core at 10 MS/s without a signal, and 27 % at 20 MS/s with one. The load of the GPU can't be read until the computer is restarted, as its driver was updated; step 9 has the time that the constellation takes.
  - With all tests running beside the app, the decode threads came too late in four places. They have a raised priority now, see the deviations.
  - All tests pass, also with both sanitizers, where the whole pass is left out: it would take a quarter of an hour. The new action of `tests/long_run` was tried 28 times by itself.
- [x] **13. Review** of the whole branch by the `reviewer` agent, which also gets the rule not to look at SatDump's code.
  *Done:* it found four bugs, a smaller one and a broken rule. All six are fixed, and nothing was rejected. Each bug has a test that fails with the old code:
  - **A crash:** removing the decoder with its window open freed the image of the constellation while the frame that was being drawn still used it. The sidebar now removes a module at the start of the next frame.
  - **Wrong frames,** one for every 6000 or so losses at random places. If the missing bits are a multiple of 24 and lie close to a marker, a frame could be taken for the same one with its bytes rotated, which is made of valid codewords too. Such frames are now compared with their rotated forms, see step 12 of [the chain](ahrpt-architecture.md#the-chain). In 100,000 losses close to a marker and 80,000 at random places, from 4.5 to 12 dB, no frame is wrong, and as many arrive as before. In one of the wrong ones, a false marker between two breaks was believed; such a marker may not add lost frames any more.
  - **Losses of an RTL-SDR counted twice under "lost",** as it reports them 0.75 s after the markers have shown them. Such a report now counts only for what the markers haven't shown.
  - **Impulses in noise passed for a signal,** once with an SNR of "inf". At least three markers are needed now, whatever their score, and the SNR is always a number.
  - **Smaller: nothing was decoded at levels above about 20,000,** as a file with another scale can have: the search for the carrier exceeded a float. A level below 1e-6 still counts as silence.
  - **The rule:** two constants were defined in two files of `bitstream/`.

  The review also had the long run remove the decoder with its window open. That showed one more mistake, of step 12: with new decode threads for each run, pressing Play nine times in 20 seconds used up the raised priorities that the system grants, for the USB thread too. The threads now stay from run to run.

  The recorded pass gives 342,498 frames now, 13 more than in step 5. A good signal takes 23 % of a core, and a weak one with lost samples 37 %, as before. All tests pass, also with both sanitizers. Only `test_slice_holds_the_same_signals` at 10 MS/s, an older test that records in real time, loses samples with the address sanitizer while other tests keep the computer busy. Alone it passes, and so does the normal build under full load.

## Deviations from the plan
| Step | The plan said | Done instead | Why |
|---|---|---|---|
| 4 | `SymbolEqualizer` and `PhaseTracker` | `dsp::Interpolator` too | The equalizer needs samples at the places of the symbols. `dsp::Resampler` can't begin at any place, as it works on a stream |
| 5 | Frames with a break are the decoder's | `bitstream::BrokenFrameDecoder` | Nothing in it is special about Metop, and it can be tested on its own |
| 5 | The power is evened out by the decoder | `dsp::PowerNormalizer` | The same |
| 5 | A stretch ends only at a break | Also where the signal ends | The best places in noise can go on in the same line for a while. They dragged the average of the real markers so far down that some stretches were thrown away |
| 5 | Two markers in a row are a signal | Its markers together must exceed those of noise by 28 nats | In noise, 93 % of the windows had two in a row, so the window would have shown an SNR of nothing |
| 8 | The processor makes the readings | `MetopAhrptMeter` | It is the larger part, and can be tested without samples |
| 10 | At the narrowest sidebar with a scroll bar, the header has the time and the size | It has the time, and the size is cut off. At the usual width, both fit beside a scroll bar | There are 66 px for 86 px of text. The name, REC and the keys need the rest |
| 10 | The window as on the plates | The dashes of the 4.5 dB line are 4 px long, on the plates 3 px, and the trace is 1.25 px wide, not 1.2 px | They are drawn with the code of the spectrum, and look like it. The plates follow at the wrap-up |
| 11 | The tooltip of an amber strip asks for at least 2.4 MHz | It says 2.2 MHz | That is where the strip turns amber, and the overlay takes it from the band rather than from what an RTL-SDR offers. The plate follows at the wrap-up |
| 12 | The decode threads have normal priority (in the architecture file) | Raised, like the radios | With all cores busy, windows were thrown away. Now they aren't, and two radios beside the decoder lose nothing even on two cores |
| 12 | 10 minutes with the HackRF and the RTL-SDR | The Airspy R2 at 10 MS/s, and a file at 20 MS/s | Neither was plugged in. They are among the checks for the user |
| 13 | The chain has the decode threads | `MetopAhrptDecodeThreads`, which the processor keeps | The system grants a raised priority to only so many new threads in a while |

## Checks for the user
- [ ] The HackRF at 20 MS/s for 10 minutes on 1701.3 MHz, and an RTL-SDR at 2.4 MS/s: whether anything shows under Dropped. This needs no satellite
- [ ] A real pass with the HackRF, recorded as CADU and as baseband at the same time: whether SatDump makes good pictures from both
- [ ] A real pass with an RTL-SDR at 2.88 or 2.4 MS/s. So far, its span was only simulated, and its own noise at 1.7 GHz isn't known
- [ ] Whether the SNR and the constellation help with pointing the antenna: whether they follow quickly enough, and are calm enough to read
- [ ] The window during a whole pass: whether the graph, "received" and "lost" say what one wants to know
