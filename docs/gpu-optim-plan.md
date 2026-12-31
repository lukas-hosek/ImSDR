# Optimizing the GPU side: plan

Design: [gpu-optim-architecture.md](gpu-optim-architecture.md). There is no page on the canvas, as nothing changes on the screen.

**Progress:** 2 of 7 steps done, working on step 3.

The user asked for the whole plan to be carried out in one go, on 2026-12-31, without waiting between the stages.

**What is worth it:** the user wants an optimization dropped if it gains only a little but makes things much more complicated. So each one has to show what it gains, in % of the GPU at 20 MS/s, and not only as a ratio.

**Measuring the whole app:** always natively, on the user's own display, never in the nested one, which would make the app slow and the numbers useless. `tests/prototypes/gpu-optim/app_gpu.py` does it.

## Steps
- [x] **1. Benchmarks.** `imsdr_benchmark` measures the spectrum at all sizes, and the waterfall: adding a line and drawing it, and drawing a picture with another view, as while zooming.
  *Tests:* the benchmark itself, against the lab's numbers for the app's FFT.
  *Done:* the spectrum needs 36 to 59 % of the GPU, within 3 % of the lab's numbers. A new line in the waterfall costs 2.6, 16 and 66 ms with 16,384, 65,536 and 262,144 bins, as much as a whole picture. The numbers can be 10 % higher once the laptop is warm, so before and after are to be measured in turns. With an argument, `imsdr_benchmark` runs only the benchmarks whose names contain it.
- [x] **2. Bindings.** `gpu::ComputePipeline` can bind storage buffers with push descriptors, and `gpu::Device` checks for the extension and the shared memory.
  *Tests:* the FFT as it is, moved to bindings, still matches numpy, without a word from Vulkan's validation.
  *Done:* all tests of the GPU and the UI pass on both drivers. The old algorithm takes 32 to 57 % of the GPU instead of 37 to 65 %, about 15 % less. With a barrier left out on purpose, the validation reports `SYNC-HAZARD-READ-AFTER-WRITE`: it can check the barriers of bound buffers.
- [ ] **3. The FFT in two halves.** `FftColumns.comp` and `FftRows.comp` replace `Fft.comp` and `AddPower.comp`, with small tables, batches and partial sums.
  *Tests:* `test_spectrum.py` and `test_gpu`, with unchanged limits, on both drivers.
- [ ] **4. Only new rows of the waterfall are drawn.**
  *Tests:* new ones in `test_waterfall.py`: pictures after every line are those that would be drawn at once.
- [ ] **5. The coarse row.** `AddToRow.comp` writes it, and `DrawWaterfall.comp` uses it.
  *Tests:* `test_waterfall.py`, with new cases for wide pixels.
- [ ] **6. The background is painted once.**
  *Tests:* screenshots before and after are identical.
- [ ] **7. Review** of the whole branch by the `reviewer` agent, after measuring the whole app and running all tests, also with the sanitizers.

## Deviations from the plan
| Step | The plan said | Done instead | Why |
|---|---|---|---|
| 3 | Two small tables of twiddles, 512 values each | One table of N values, as before | Measured again with more rounds, the small ones gain nothing at any size |

## Checks for the user
- [ ] On the desktop with the GeForce RTX 5080: the spectrum and the waterfall look as before, and `imsdr_benchmark` isn't slower than on `main`.
- [ ] With a real SDR: the spectrum and the waterfall while tuning, zooming and panning.
- [ ] Decide on the overlap, see the architecture file.
