# Optimizing the GPU side: architecture

The spectrum and the waterfall take most of the GPU of the laptop that is meant for receiving in the field. This is where the time goes, what was tried, and the design that comes out of it. The steps are in [gpu-optim-plan.md](gpu-optim-plan.md). Nothing changes on the screen, so the design canvas isn't involved.

## The profile

**Laptop:** Core i5-1035G1 with UHD Graphics (Ice Lake GT1): 32 execution units (EUs) of 7 threads, up to 1050 MHz. The GPU shares its memory and the 6 MB L3 of the CPU. Mesa 25.2.8.

**The whole app,** on the real display, 1440 × 900 at 60 frames per second, playing noise with four signals at 20 MS/s. The busy time is the kernel's, over 10 s:

| FFT size | GPU busy | GPU clock | GPU power | |
|---|---|---|---|---|
| 1024 | 49 % | 670 MHz | 4.1 W | |
| 16,384, the default | 62 % | 906 MHz | 4.9 W | |
| 65,536 | 96 % | 1047 MHz | 7.4 W | |
| 262,144 | 98 % | 1047 MHz | 7.5 W | can't keep up: 30 frames and 18 lines per second instead of 60 and 25 |

**Shares of the busy time,** from the driver's list of all dispatches and draws (`INTEL_MEASURE`), over 120 frames. The waterfall wasn't full yet with the two large sizes, so its share still grows:

| FFT size | FFT with adding up the power | Drawing the waterfall | ImGui, with clearing the window |
|---|---|---|---|
| 1024 | 86 % | 2 % | 12 % |
| 16,384 | 82 % | 8 % | 10 % |
| 65,536 | 62 % | 30 % | 7 % |
| 262,144 | 62 % | 34 % | 4 % |

- **The FFT hardly calculates.** In its four or five passes, the EUs wait 86 to 97 % of the time, and the main arithmetic pipe is busy for 2 to 14 %. Every pass reads and writes all values in memory.
- **The waterfall is drawn anew for every line,** and each pixel looks at all of its bins, one at a time. With a full history of 262,144 bins, one picture takes 64 ms.
- **The background is painted twice:** the swapchain clears the window, 0.20 ms, and ImGui then fills it with the same colour, 0.35 ms, of 1.2 ms for a frame.

## How it was measured

`tests/prototypes/gpu-optim/`:
- `Lab.cpp` runs any series of compute shaders, times each with timestamps on the GPU, and reads its performance counters. `lab.py` describes the series, and compares the result with numpy.
- `explore.py` compares whole ways to calculate the spectrum, `search.py` tries all shapes of the two halves, and `waterfall.py` compares ways to draw the waterfall. `baseline.py` is the app's FFT at all sizes.
- `app_gpu.py` measures the whole app. **Always on the user's own display:** in the nested one of the `gui-test` skill, showing the frames costs more than the app itself.

The variants run in turns, and the medians of several rounds count, as the GPU's speed drifts by some percent. The numbers below are for 2^18 samples of progress, 13.1 ms of signal at 20 MS/s. Transforms overlap by 75 %, so they read four times as many samples.

The driver needs `dev.i915.perf_stream_paranoid = 0` for the counters. It gives all percentages about 55 times too high, as it takes the clock of the timestamps for that of the GPU; the lab scales them so that "GPU Busy" is 100 %.

## The FFT

### The design

**Two passes instead of up to six.** A transform of N = A × B samples is done in two halves (the four-step algorithm):
1. `FftColumns.comp`: windows the samples, does the A-point transforms of the columns, multiplies by the twiddles between the halves, and writes all of it to the work buffer.
2. `FftRows.comp`: does the B-point transforms of the rows, and adds up the power of its bins over all transforms of the batch, in registers. Only the sums go to memory.

Each half does its 32 to 512 points in shared memory, in two or three stages of radix 8 and 4. So a value goes to memory once instead of up to six times, and `AddPower.comp` isn't needed any more.

**Shapes.** The same for every GPU:

| Points | Stages | Rows in a workgroup |
|---|---|---|
| 32 | 8 · 4 | 4 |
| 64 | 8 · 8 | 2 |
| 128 | 8 · 4 · 4 | 2 |
| 256 | 8 · 8 · 4 | 4 |
| 512 | 8 · 8 · 8 | 4 |

- A = N / 64, but from 32 to 512. So the rows have 32 points at N = 1024, 64 up to 32,768, and then up to 512.
- A workgroup does 8 columns side by side, a cache line of 64 bytes. An invocation has 16 values at a time: two butterflies of radix 8, or four of radix 4.
- The most shared memory is 512 × 8 pairs of floats, 32 KB. The largest workgroups have 256 invocations. Vulkan promises only 16 KB and 128, but drivers for desktops have more: Intel's and llvmpipe allow 1024 invocations. `gpu::Device` checks both.

**Batches.** The work buffer has 2^18 values, 2 MB, instead of twice 8 MB. The transforms of a submission go through it in batches, so that the second half finds in the cache what the first one wrote.

**Partial sums.** With short rows, a batch gives too few workgroups to keep the GPU busy. So below N = 16,384, a batch is divided into 16,384 / N parts, whose sums are kept apart. `FinishLine.comp` adds up the parts at the end of a line.

**Few lookups:**
- Twiddles between the halves: from the table of N values, one for each butterfly and up to three for the powers of two. The others are products of these.
- Twiddles inside of a half: from the same table, three lookups for a butterfly of radix 8, two for radix 4, and products of them.
- The window: min(N, 8192) pairs of a value and the difference to the next one, with linear interpolation. That is accurate to 2e-7. A table for all values would be no slower up to N = 131,072, but takes 17.4 % of the GPU instead of 15.6 with 262,144. The limit is a single constant. A short stretch, before a retune, reads it with a larger step, as it does today.

**Bindings.** The two shaders reach their buffers through push descriptors instead of addresses. The driver then has cheaper instructions for them: that saves 15 to 20 % of the time, 1.1 to 1.7 % of the GPU. And Vulkan's validation sees which buffers they use, so it reports a missing barrier between the passes, which it can't with addresses. `VK_KHR_push_descriptor` is an extension of Vulkan 1.3, which all drivers for desktops have. The other shaders keep their addresses, where speed doesn't matter.

### What it gains

| FFT size | Before | After | | Largest error, before | After |
|---|---|---|---|---|---|
| 1024 | 4.72 ms | 0.96 ms | 4.9 × | 1.0e-6 | 2.0e-7 |
| 2048 | 4.74 ms | 0.81 ms | 5.8 × | 7.8e-7 | 2.1e-7 |
| 4096 | 5.12 ms | 0.81 ms | 6.3 × | 6.8e-7 | 2.2e-7 |
| 8192 | 5.73 ms | 0.93 ms | 6.2 × | 4.9e-7 | 2.7e-7 |
| 16,384 | 5.93 ms | 0.92 ms | 6.5 × | 4.5e-7 | 3.4e-7 |
| 32,768 | 6.22 ms | 1.00 ms | 6.2 × | 3.6e-7 | 3.5e-7 |
| 65,536 | 6.52 ms | 1.19 ms | 5.5 × | 3.5e-7 | 3.4e-7 |
| 131,072 | 7.21 ms | 1.37 ms | 5.3 × | 4.0e-7 | 4.7e-7 |
| 262,144 | 7.46 ms | 1.65 ms | 4.5 × | 4.7e-7 | 6.0e-7 |

The error is that of the amplitudes, relative to the average amplitude, as in `test_spectrum.py`, whose limit is 3e-6.

### What each idea contributes

The time without it, with everything else in place. At 262,144 the time depends on the memory that the driver happens to get, by up to 40 %, so only large differences count there:

| Without | 1024 | 16,384 | 262,144 |
|---|---|---|---|
| Everything in place | 0.96 ms | 0.94 ms | 1.65 ms |
| Bindings instead of addresses | 1.10 | 1.13 | 2.35 |
| Pairs in shared memory, instead of two arrays | 0.97 | 1.04 | 2.22 |
| Products of twiddles between the halves | 1.32 | 1.30 | 2.06 |
| Products of twiddles inside of a half | 1.00 | 1.04 | 2.21 |
| A window of at most 8192 values | 0.97 | 0.92 | 2.16 |
| Partial sums | 2.12 | – | – |
| Batches of 2 MB, instead of 8 | 1.27 | 1.07 | 1.42 |
| Rows of 64 points, instead of equal halves | – | 1.10 | 1.93 |
| 16 values in an invocation, instead of 8 | 1.06 | 1.06 | 2.12 |
| 8 columns in a workgroup, instead of 4 | 1.19 | 1.09 | 2.20 |

### What was tried and dropped

| Idea | Result |
|---|---|
| The app's algorithm with bindings | 12 % faster |
| The app's algorithm with constants of the preprocessor instead of specialization | No difference |
| The app's algorithm in cache-sized batches | 5 to 40 % slower: more barriers, and it still goes to memory four times |
| Values of 16 bits between the halves | Error 7e-5 instead of 4e-7, and hardly faster |
| Radix 16 | Slower than 8 · 8 and 8 · 4 in nearly every place |
| Subgroups of 16 or 32 invocations | 45 % and 8 times slower. The driver takes 8 by itself |
| The whole transform in one workgroup, up to N = 4096 | 1 % of the GPU less at 1024, but slower at 4096, and one more shader |
| The second half of a batch beside the first half of the next | Slower, with more memory in use |
| Two tables of 512 twiddles, for coarse and fine steps, instead of one of size N | No difference at any size, once measured with enough rounds |
| A gap of 1 to 3 cache lines between the rows of the work buffer, against conflicts in the cache | No difference. From 65,536 on, the time still varies by up to 40 % with the memory that a run happens to get |
| Taking turns in shared memory to save a barrier | No faster |
| Sharing work between overlapping transforms | Not built. With the window applied to the spectrum instead of the samples, the quarters that transforms share could be transformed once. But each quarter then gives N values, so only the first radix-4 step is saved, and windowing needs the neighbours of each bin |
| Less overlap, 50 % instead of 75 % | Not built: half the work, but some samples then hardly count. The user decided to keep 75 %, see below |

## The waterfall

**Only new rows are drawn.** `gpu::Waterfall` keeps the pixels of the last picture as a ring of rows, and what each of them shows: a version, which a row of the history gets anew with every line that goes into it. `Draw()` compares that with what each row should show now, and has only the others drawn. A new line then costs one row instead of 490, and nothing has to be moved. When the view changes, such as with a zoom, all rows differ and are drawn. The table of rows for the shader gets the place of each in the picture. The picture is copied from the ring to the image in up to two pieces.

**A second, coarse row.** Behind the levels of each row are the strongest of every 16 bins, 1/16 of the memory. A pixel takes the bins at its ends from the fine row and everything in between from the coarse one, so that it finds exactly the same level. Both are read 16 bytes at a time. `AddToRow.comp` writes both rows. The history gets 272 MB instead of 256, so that it still holds as many rows.

| One full picture, 1084 × 490 | Today | Word by word | 16 bytes at a time | With the coarse row |
|---|---|---|---|---|
| 16,384 bins | 2.3 ms | 1.6 ms | 1.8 ms | 2.0 ms |
| 65,536 bins | 16.3 ms | 8.6 ms | 3.5 ms | 2.6 ms |
| 262,144 bins | 63.8 ms | 32.6 ms | 13.1 ms | 4.8 ms |

Drawing only new rows would do for a view that stands still. The coarse row is for zooming and panning, which change the whole picture in every frame.

## The background

ImGui's main window is drawn with a transparent background, as the swapchain has already cleared to the same colour. ImGui's flag `NoBackground` would also remove the window's border.

## The whole app, before and after

Measured like the profile, both in the same night, with 25 lines per second. The GPU lowers its clock when it has little to do, so the work is the busy time as if it always ran at 1050 MHz:

| FFT size | GPU busy | GPU clock | Work | GPU power | Power of the whole processor |
|---|---|---|---|---|---|
| 1024 | 47 → 18 % | 656 → 311 MHz | 29 → 5 % | 4.1 → 1.6 W | 11.3 → 7.7 W |
| 16,384 | 61 → 18 % | 890 → 321 MHz | 52 → 5 % | 5.3 → 1.6 W | 13.2 → 7.7 W |
| 65,536 | 96 → 21 % | 1045 → 344 MHz | 95 → 7 % | 7.3 → 1.8 W | 14.6 → 8.2 W |
| 262,144 | 98 → 25 % | 1046 → 445 MHz | 97 → 10 % | 8.0 → 2.1 W | 14.4 → 8.9 W |

With 262,144 bins, the app now draws 60 frames and 25 lines per second, instead of 30 and 18. Of what is left at 16,384 bins, the FFT has 71 %, ImGui with clearing the window 24 %, and the waterfall 4 %.

## Classes and interfaces

- `gpu::ComputePipeline` can have bindings: a number of storage buffers, given to the constructor. `Run()` gets a variant that takes the buffers, and the number of workgroups instead of items.
- `gpu::Device` requires `VK_KHR_push_descriptor`, workgroups of 256 invocations, and 32 KB of shared memory.
- `gpu::SpectrumAnalyzer` keeps its interface, its timing and its meaning. Inside, `FftPass` and the second work buffer go, and the batches and partial sums come.
- `gpu::Waterfall` keeps its interface.
- `imsdr_benchmark` measures the spectrum and the waterfall too.

## Testing

- `test_spectrum.py` compares all sizes, windows, block lengths and short stretches with numpy, on the real GPU and on llvmpipe, with Vulkan's validation. Its limits stay as they are.
- `test_waterfall.py` compares pictures with numpy. New: a picture drawn after every line has to be the same as one drawn at the end, also with several lines in a row, when old rows leave the history, and between changes of the view; and wide pixels whose ends fall anywhere in the coarse row.
- The buffers of the FFT are bound, so Vulkan's synchronization validation checks its barriers in every run of the tests.

## Decisions for the user

- **Overlap:** 50 % instead of 75 % would halve what is left of the FFT. The spectrum would look a little noisier, and a short burst between two transforms could show weaker. The user decided to keep 75 %, as the FFT now needs only 8 to 16 % of the GPU.
- **Other GPUs:** all numbers are from this laptop. The design uses nothing that is specific to Intel, but its shapes were chosen here. On the desktop with the GeForce, only correctness and a rough comparison are needed, as it has power to spare.
