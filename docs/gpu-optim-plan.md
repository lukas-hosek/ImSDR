# Optimizing the GPU side: plan

Design: [gpu-optim-architecture.md](gpu-optim-architecture.md). There is no page on the canvas, as nothing changes on the screen.

**Progress:** all 7 steps done. The user tries it next.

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
- [x] **3. The FFT in two halves.** `FftColumns.comp` and `FftRows.comp` replace `Fft.comp` and `AddPower.comp`, with small tables, batches and partial sums.
  *Tests:* `test_spectrum.py` and `test_gpu`, with unchanged limits, on both drivers.
  *Done:* all tests pass with unchanged limits, on both drivers. In the app's own code, with blocks of 131,072 samples, the spectrum takes 8 to 15 % of the GPU instead of 36 to 60 %, for example 9.4 % instead of 45 % with 16,384 samples: 4 to 5 times less at every size. That is a little more than in the lab, as a block makes two batches with fewer transforms. `maintenance4` had to be enabled, a mandatory feature of Vulkan 1.3, as the C++ code sets the size of the workgroups. The twiddles inside of a half come from the big table too, which saves two tables.
- [x] **4. Only new rows of the waterfall are drawn.**
  *Tests:* new ones in `test_waterfall.py`: pictures after every line are those that would be drawn at once.
  *Done:* the pictures after every line are those that would be drawn at once, and also after 400 random lines, zooms, retunes, resizes and changes of the palette; with a mistake on purpose, a row that keeps its old version, that test fails. On top of step 5, a new line costs 0.22 ms instead of 1.64 with 16,384 bins, and about 0.5 instead of 3.4 with 262,144, which is 3.5 to 7 % of the GPU. In the whole app, on the laptop's own display, the GPU is busy for 19 % at 323 MHz instead of 23 % at 403 MHz, a third less work, and at 262,144 bins 27 % at 466 MHz instead of 33 % at 482, with 2.2 W instead of 2.8. That is worth its 37 lines, so it stays. `ReadImage` of the tests left the image in another layout, which only shows now that a picture is drawn onto the last one; it puts it back.
- [x] **5. The coarse row.** `AddToRow.comp` writes it, and `DrawWaterfall.comp` uses it.
  *Tests:* `test_waterfall.py`, with new cases for wide pixels.
  *Done:* the pictures are the same as those of numpy, also with 17 to 330 bins for a pixel. A whole picture takes 1.6 ms instead of 2.6 with 16,384 bins, 2.7 instead of 16.3 with 65,536, and 3.1 instead of 66 with 262,144.
- [x] **6. The background is painted once.**
  *Tests:* screenshots before and after are identical.
  *Done:* the window is identical in all three themes, except for the CPU load in the status bar. ImGui's `NoBackground` would also have removed the border, so only the fill is left out, with one line. In the whole app, on the laptop's own display and measured twice in turns, the GPU is busy for 17.6 % instead of 19.4 %, at the same clock.
- [x] **7. Review** of the whole branch by the `reviewer` agent, after measuring the whole app and running all tests, also with the sanitizers.
  *Done:* the whole app needs a tenth of the GPU's work at the default size, and keeps up with 262,144 bins; the table is in the architecture file. All tests pass in the normal build. `--vulkan-validation` reported nothing while playing, zooming, panning, resizing, and changing the size, line rate, speed and theme.

  **The sanitizers:** all C++ tests pass with both, and so do the Python tests, but for `test_slice_holds_the_same_signals` of the recorder, which loses samples: with the slices of 2 MHz and more in the `address` build, and in two of these three cases in the `thread` build. `main` fails in the same cases in the `address` build, three times out of three, so it isn't from this branch. It wasn't looked into any further.

  **The review** found two bugs, both in the waterfall and both from this branch. Now there are tests for them, which failed before the fix, on the GPU as well as on llvmpipe:
  - `AddToRow.comp` wrote outside of a row of 1024 bins, as that is only half a workgroup: into the next row, and after 87 minutes behind the end of the buffer. It returns there now.
  - A waterfall higher than 4096 pixels wrote behind the end of the table of rows, since the empty rows are in it too. The table has room for 16,384 now, in the memory that was there already.

  Also fixed:
  - `gpu::Device` checks that workgroups can be as large as the FFT's
  - `test_window` also covers a window with interpolation
  - The prototypes got a README, and lines that were too long are wrapped
  - Mistakes in these documents, and in a comment about what the validation can see

  Rejected: dropping the limit of the window's table, which the review doubted. Measured again, it saves 2 % of the GPU with 262,144 bins, for a single constant.

## Deviations from the plan
| Step | The plan said | Done instead | Why |
|---|---|---|---|
| 3 | Two small tables of twiddles, 512 values each | One table of N values, as before | Measured again with more rounds, the small ones gain nothing at any size |
| 4, 5 | Only new rows first, then the coarse row | The other way round | The user doubts that drawing only new rows gains much. It has to show that on top of the faster drawing |

## Checks for the user
- [x] On the desktop with the GeForce RTX 5080: `imsdr_benchmark gpu` isn't slower than at commit 9074162, the first one that has these benchmarks. That commit still has the old FFT and waterfall. The numbers are below.
- [ ] On the same desktop: the spectrum and the waterfall look as before, also with 1024 bins. They look right in screenshots, but weren't compared with the old version.
- [ ] With a real SDR: the spectrum and the waterfall while tuning, zooming and panning.
- [x] Decide on the overlap: it stays at 75 %.

## On the GeForce RTX 5080
Measured on 2026-12-31 with driver 620.85.02. All tests pass in the normal build, those of the spectrum and the waterfall on the GeForce and on llvmpipe. The sanitizers weren't run there. The whole app, in the nested display with `--vulkan-validation`, reported nothing with 1024, 16,384 and 262,144 bins while playing, zooming, panning and resizing.

`imsdr_benchmark gpu` at commit 9074162 and at 2fd399c, both as Release builds, run in turns. The numbers are medians of three rounds, and include the time for handing the work to the GPU:

| Spectrum at 20 MS/s, FFT size | Before | After |
|---|---|---|
| 1024 to 4096 | 0.7 % | 0.7 % |
| 8192 | 0.9 % | 0.8 % |
| 16,384 | 0.7 % | 0.7 % |
| 32,768 | 0.8 % | 0.7 % |
| 65,536 | 0.9 % | 0.7 % |
| 131,072 | 1.1 % | 0.9 % |
| 262,144 | 1.1 % | 0.7 % |

| Waterfall, 1084 × 490 | A new line, before | After | Another view, before | After |
|---|---|---|---|---|
| 16,384 bins | 51 µs | 47 µs | 41 µs | 40 µs |
| 65,536 bins | 168 µs | 49 µs | 159 µs | 66 µs |
| 262,144 bins | 629 µs | 61 µs | 620 µs | 89 µs |
