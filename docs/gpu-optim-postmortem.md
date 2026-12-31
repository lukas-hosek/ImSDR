# Optimizing the spectrum and the waterfall: a postmortem

ImSDR calculates and draws its spectrum and its waterfall on the graphics processor (GPU). On the laptop that is meant for receiving in the field, on battery, that kept the GPU busy for 61 % of the time, and with the largest spectrum it couldn't keep up. This is where that time went, what was changed and why, what it gained, and what was tried and dropped. The work was done on the branch `gpu-optim` in December 2026. How it works today is in [architecture.md](architecture.md#signal-processing-code), more briefly.

**In short:**

- **The GPU has about a tenth of the work** at the default size of the spectrum. The laptop's processor, which includes the GPU, takes 7.7 W instead of 13.2.
- **The largest spectrum is smooth now:** 60 frames and 25 lines per second, instead of 30 and 18.
- **The picture is the same.** Nothing was made coarser or left out.
- **Memory was the problem, not arithmetic.** The GPU waited for its memory for about nine tenths of the time. The new way of calculating goes there once instead of up to six times.
- **A strong graphics card hardly notices.** On a GeForce RTX 5080, the spectrum took about 1 % before and still does. Only the waterfall of large spectra got much faster there.
- **The review found two bugs** that all tests had missed. Both wrote to memory that belonged to something else.

## Contents

1. [The problem](#the-problem)
2. [How it was measured](#how-it-was-measured)
3. [Where the time went](#where-the-time-went)
4. [What was chosen, and why](#what-was-chosen-and-why)
5. [Results](#results)
6. [Is the picture still right?](#is-the-picture-still-right)
7. [What the review found](#what-the-review-found)
8. [What it can't do, and what wasn't tested](#what-it-cant-do-and-what-wasnt-tested)
9. [What else was tried](#what-else-was-tried)
10. [Lessons](#lessons)

Some words that come up often:

| | |
|---|---|
| FFT, transform | The calculation that turns a stretch of samples into a spectrum. Its size is the number of samples, 1024 to 262,144, and 16,384 by default |
| Bin | One of the frequencies in that spectrum. An FFT gives as many bins as it takes samples |
| Line | One spectrum, the average of many FFTs. The waterfall gets 25 of them in a second, by default |
| Compute shader | A small program that the GPU runs many times side by side |
| Workgroup | Up to 256 of these runs that work together and share a little fast memory, the **shared memory** |
| Twiddles | The factors, sines and cosines, that an FFT multiplies by between its steps |

## The problem

A HackRF delivers 20 million samples in a second. Every one of them goes into the spectrum, and not just once: neighbouring FFTs overlap by 75 %, so that no short signal falls between two of them. So the GPU transforms 80 million samples in a second.

An FFT works in passes. Each one combines the values in small groups, and after four to six passes every sample has met every other one. The old code did each pass over a whole block of samples: read everything from memory, combine it, write everything back.

The waterfall is a picture of the last lines, one above the other. When a line arrived, the whole picture was drawn anew, and each pixel looked at all the bins that it covers, to show the strongest. With 262,144 bins on about a thousand pixels, that is some 240 bins for a pixel, half a million pixels, 25 times in a second.

On a desktop's graphics card, that is nothing. A laptop's GPU is much weaker, and it shares its memory and its power with the CPU, which has to receive at the same time.

## How it was measured

- **Laptop:** Core i5-1035G1 with UHD Graphics (Ice Lake GT1), up to 1050 MHz. The GPU uses the main memory and the 6 MB L3 cache of the CPU. Mesa 25.2.8.
- **Desktop:** GeForce RTX 5080, driver 620.85.02.
- **The whole app,** on the laptop's own display, 1440 × 900 at 60 frames per second, playing noise with four signals at 20 MS/s: how long the GPU was busy, its clock and its power, over 10 s. In a nested display, as the UI tests use, showing the frames costs more than the app itself, so those numbers would be useless.
- **The app's own routines:** `imsdr_benchmark gpu` measures the spectrum at all sizes and the waterfall.
- **Variants:** a small lab, `Lab.cpp`, runs any series of compute shaders, times each on the GPU, reads the GPU's performance counters, and compares the result with numpy. The variants took turns, and the median of several rounds counts, as the GPU's speed drifts by some percent.

All these programs are in [`tests/prototypes/gpu-optim/`](../tests/prototypes/gpu-optim/README.md).

**Busy time alone is misleading.** A GPU that has little to do lowers its clock and then takes longer for the same work. So the results for the whole app also give the **work**: the busy time as if the clock were always 1050 MHz.

An optimization stayed only if it gained enough for what it made more complicated. So each was measured in % of the GPU, and not only as "so many times faster".

## Where the time went

The shares of the GPU's busy time in the whole app:

| FFT size | FFT, with adding up the power | Waterfall | The rest of the window |
|---|---|---|---|
| 1024 | 86 % | 2 % | 12 % |
| 16,384 | 82 % | 8 % | 10 % |
| 65,536 | 62 % | 30 % | 7 % |
| 262,144 | 62 % | 34 % | 4 % |

The waterfall wasn't full yet with the two large sizes. Its share still grows from there.

- **The FFT hardly calculated.** In its passes, the GPU's cores waited for 86 to 97 % of the time, and the main unit for arithmetic was busy for 2 to 14 %. Every pass read and wrote all values in memory.
- **The waterfall did the same work again and again.** A new line changes one row of 490, but all were drawn. One picture with 262,144 bins took 66 ms, where a frame has 17.
- **The background was painted twice:** once by clearing the window, and then once more by the library that draws the controls, in the same colour.

## What was chosen, and why

### The FFT in two halves

**The idea.** The samples of one FFT are laid out as a table. The first half transforms its columns, the second one its rows, with a multiplication in between. This is known as the four-step algorithm. A column or a row has only 32 to 512 values, few enough for the shared memory of a workgroup. So each half does all of its small steps there, and a value goes to the main memory only once, between the two halves, instead of up to six times.

**Adding up on the way.** A line is the average of many FFTs. The old code wrote the result of each FFT to memory, and another shader read it back to add it up. Now the second half adds up while it calculates, and only the sums go to memory.

**Small batches.** The first half writes 2 MB, and then the second one reads them. That little is still in the cache when it is needed. The old code worked through 8 MB at a time.

**Shapes.** An FFT of N samples has N / 64 rows, but at least 32 and at most 512. Rows of 64 values are better than two equal halves, as they need fewer steps. A workgroup takes 8 columns side by side, because memory comes in pieces of 64 bytes, which is 8 values.

**Fewer lookups.** The twiddles are in a table, as Vulkan doesn't promise accurate sines. Looking up all of them is slower than looking up a few and multiplying these with each other. The window function, which fades out the ends of each FFT, has at most 8192 values in its table, with a straight line in between. That is accurate to 2 parts in 10 million.

**Bound buffers.** A shader can reach its memory by an address, or through a buffer that is bound to it. Intel's driver has cheaper instructions for the second kind. That made even the old FFT about 15 % faster. It also lets Vulkan's validation find a forgotten barrier, the command that makes one shader wait for the result of another.

What each idea contributes: the time for 13 ms of signal in the lab, when only this one is taken away. At 262,144 the time depends on which memory the driver happens to get, by up to 40 %, so only large differences count there.

| Without | 1024 | 16,384 | 262,144 |
|---|---|---|---|
| Nothing taken away | 0.96 ms | 0.94 ms | 1.65 ms |
| Bound buffers | 1.10 | 1.13 | 2.35 |
| Pairs of numbers in shared memory, instead of two separate arrays | 0.97 | 1.04 | 2.22 |
| Products of twiddles between the halves | 1.32 | 1.30 | 2.06 |
| Products of twiddles inside of a half | 1.00 | 1.04 | 2.21 |
| A window of at most 8192 values | 0.97 | 0.92 | 2.16 |
| Sums in parts, for small FFTs | 2.12 | – | – |
| Batches of 2 MB, instead of 8 | 1.27 | 1.07 | 1.42 |
| Rows of 64 values, instead of two equal halves | – | 1.10 | 1.93 |
| 16 values for each run of a shader, instead of 8 | 1.06 | 1.06 | 2.12 |
| 8 columns in a workgroup, instead of 4 | 1.19 | 1.09 | 2.20 |

"Sums in parts" is for FFTs below 16,384. With short rows, a batch gives the GPU too few workgroups to keep it busy. So the batch is divided into up to 16 parts with sums of their own, which are added up at the end of the line.

### The waterfall

**Only new rows are drawn.** The pixels of the last picture are kept, as a ring of rows, together with what each of them shows. Before drawing, the app compares that with what each row should show now. After a new line, one row differs. After a zoom, all of them do. Nothing has to be moved, as the ring only gets another beginning.

**A second, coarse row.** Next to the levels of each line, the strongest of every 16 bins is stored. A pixel that covers hundreds of bins takes the ones at its two ends from the fine row and everything in between from the coarse one. The result is exactly the same level, with a fraction of the reading. It takes 1/16 more memory, 272 MB instead of 256.

The two complement each other. The first makes the normal case nearly free, the second one zooming and panning, where every pixel changes in every frame.

**Was the first one worth it?** The user doubted it, so it was built last and measured on top of the other. In the whole app, at the default size, it took the GPU from 23 % at 403 MHz to 19 % at 323 MHz. That is a third of the work that was left by then, though only a small part of what there was at the beginning. For 37 lines of code, it stayed.

### The background

The controls' library leaves out its background, as the window is already cleared to that colour. This is one line, and took the GPU from 19.4 to 17.6 % busy.

## Results

### On the laptop

The whole app, before → after, measured in the same night:

| FFT size | GPU busy | GPU clock | Work | Power of the GPU | Power of the whole processor |
|---|---|---|---|---|---|
| 1024 | 47 → 18 % | 656 → 311 MHz | 29 → 5 % | 4.1 → 1.6 W | 11.3 → 7.7 W |
| 16,384, the default | 61 → 18 % | 890 → 321 MHz | 52 → 5 % | 5.3 → 1.6 W | 13.2 → 7.7 W |
| 65,536 | 96 → 21 % | 1045 → 344 MHz | 95 → 7 % | 7.3 → 1.8 W | 14.6 → 8.2 W |
| 262,144 | 98 → 25 % | 1046 → 445 MHz | 97 → 10 % | 8.0 → 2.1 W | 14.4 → 8.9 W |

With 262,144 bins, the old app drew 30 frames and 18 lines per second, and the new one 60 and 25. So it does more there for that tenth of the work.

The spectrum alone, in % of the GPU at 20 MS/s, from `imsdr_benchmark`:

| FFT size | Before | After | |
|---|---|---|---|
| 1024 | 35.6 % | 8.2 % | 4.3 × |
| 2048 | 36.7 % | 7.4 % | 5.0 × |
| 4096 | 38.7 % | 8.4 % | 4.6 × |
| 8192 | 44.1 % | 8.3 % | 5.3 × |
| 16,384 | 45.8 % | 8.6 % | 5.3 × |
| 32,768 | 47.5 % | 9.5 % | 5.0 × |
| 65,536 | 50.6 % | 11.6 % | 4.4 × |
| 131,072 | 55.9 % | 12.8 % | 4.4 × |
| 262,144 | 58.9 % | 15.4 % | 3.8 × |

The waterfall, 1084 × 490 pixels:

| Bins | A new line, before | After | Another view, such as a zoom, before | After |
|---|---|---|---|---|
| 16,384 | 2.6 ms | 0.22 ms | 2.5 ms | 1.7 ms |
| 65,536 | 16.3 ms | 0.25 ms | 16.5 ms | 2.8 ms |
| 262,144 | 66 ms | 0.45 ms | 66 ms | 3.3 ms |

These numbers are from a quiet laptop. In a run beside other open programs, those of the FFT were 11 to 45 % higher. So before and after should always be measured in turns.

Of what is left at the default size, the FFT has 71 %, the rest of the window 24 %, and the waterfall 4 %.

### On the desktop

The same benchmark on the GeForce RTX 5080, the median of three rounds. Here the numbers include the time for handing the work to the GPU, which is a large part of such short work:

| FFT size | Before | After |
|---|---|---|
| 1024 to 4096 | 0.7 % | 0.7 % |
| 8192 | 0.9 % | 0.8 % |
| 16,384 | 0.7 % | 0.7 % |
| 32,768 | 0.8 % | 0.7 % |
| 65,536 | 0.9 % | 0.7 % |
| 131,072 | 1.1 % | 0.9 % |
| 262,144 | 1.1 % | 0.7 % |

| Bins | A new line, before | After | Another view, before | After |
|---|---|---|---|---|
| 16,384 | 51 µs | 47 µs | 41 µs | 40 µs |
| 65,536 | 168 µs | 49 µs | 159 µs | 66 µs |
| 262,144 | 629 µs | 61 µs | 620 µs | 89 µs |

The design was made for a weak GPU that shares its memory, and its shapes were chosen on one. What mattered here is that nothing got slower on a GPU of a very different kind.

## Is the picture still right?

**The spectrum** is compared with numpy at all sizes, with all windows, with blocks of any length and with short stretches between two retunes. The limits of these tests stayed as they were. The largest error, relative to the average amplitude, is now 2 to 6 parts in 10 million, where it was 3.5 to 10. The small FFTs got more accurate, those of 131,072 and more slightly less.

**The waterfall** has new tests: a picture that is drawn after every line has to be the same as one that is drawn at once, also between zooms, retunes and changes of the size, and after old rows have left the history. Pixels that cover 17 to 330 bins have to show the same level as numpy.

**On which GPUs:** the tests run on the real GPU and on `llvmpipe`, a Vulkan driver that runs on the CPU, with Vulkan's validation. They pass on the laptop and on the desktop.

**The whole window,** original and new app, was compared in screenshots:

| | Difference |
|---|---|
| Stopped, in all six themes | None, except for the CPU load in the status bar |
| After playing the same recording, with 1024, 16,384 and 262,144 bins | At most 273 pixels of the spectrum and the waterfall, by up to 4 of 255 steps, which is rounding |

These screenshots are from the nested display on the laptop, where Vulkan runs on `llvmpipe`. On the real display, the user tried the app with a real SDR, and everything works.

## What the review found

An independent review of the whole branch found two bugs. All tests had passed, and Vulkan's validation had been silent. Both were in the new code of the waterfall.

**With 1024 bins, it wrote into the next row.** The shader that stores a line handles 64 pairs of its coarse row at a time, but a line of 1024 bins has only 32. The rest went into the place behind it. That was usually free, so nothing was seen. But the rows move through the memory of the history, and after 87 minutes they reach its end. There, the shader wrote behind the end of the buffer. On `llvmpipe` that crashed, and on a real GPU it could have cost the connection to it, and with it the app.

**A window higher than 4096 pixels wrote behind the end of a table.** The history has at most 4096 rows, and so did the table of rows to draw. But rows that are still empty are in it too. It has room for 16,384 now.

Both have tests, which failed before the fix and pass now.

The review also asked for a check that the GPU allows workgroups as large as those of the FFT, for a test of the interpolated window, and for corrections in the documents. One proposal was rejected: a full table for the window instead of the interpolated one. Measured again, that takes 17.4 % of the GPU instead of 15.6 with 262,144 bins, and the interpolation costs only a single constant.

## What it can't do, and what wasn't tested

- **Other GPUs.** It was measured on one Intel and one NVIDIA GPU. AMD's weren't tried, and neither were newer ones of Intel.
- **Very old or very small GPUs.** The FFT needs workgroups of 256 and 32 KB of shared memory, more than Vulkan promises, and the extension `VK_KHR_push_descriptor`. Drivers for desktops have all of that. Without it, the app doesn't start, and says why.
- **How much longer the battery lasts.** Only the power was measured.
- **The old and the new window side by side on a real GPU.** The tests compare the spectrum and the waterfall with numpy there, on the Intel GPU and on the GeForce, and the window looks right. But the screenshots of both versions are only from `llvmpipe`.
- **The whole app with Vulkan's validation on the Intel GPU.** It reported nothing in the nested display, which means `llvmpipe` on the laptop, and nothing on the desktop. On the Intel GPU, only the tests of the shaders ran with it.
- **Steady times with large FFTs.** From 65,536 on, the time varies by up to 40 % from one start of the app to the next, with the memory that it happens to get. Gaps between the rows, against conflicts in the cache, didn't help.
- **The sanitizers on the desktop.** On the laptop, they report nothing. `test_slice_holds_the_same_signals` of the recorder loses samples with them, with this branch as well as without it.

## What else was tried

### For the spectrum

| Approach | Result | Why not |
|---|---|---|
| The old FFT with bound buffers | 12 % faster in the lab, 15 % in the app | It still goes to memory in every pass. It was a step on the way |
| The old FFT in batches that fit into the cache | 5 to 40 % slower | More barriers, and still four times to memory |
| The old FFT with fixed sizes in the code, instead of ones that are set at the start | No difference | |
| Numbers of 16 bits between the halves | Hardly faster | An error of 7 parts in 100,000 instead of 4 in 10 million |
| Steps of 16 values at once | Slower than 8 · 8 and 8 · 4 in nearly every place | |
| Making the GPU run 16 or 32 at a time (subgroups) | 45 % slower, and 8 times slower | The driver takes 8 by itself, which is best |
| The whole FFT in one workgroup, up to 4096 | 1 % of the GPU less at 1024, but slower at 4096 | One more shader for that |
| The second half of a batch beside the first half of the next | Slower | More memory in use at the same time |
| Two small tables of twiddles instead of one large one | No difference at any size | It had looked better, until it was measured with more rounds |
| Taking turns in shared memory to save a barrier | No faster | |
| Sharing work between overlapping FFTs | Not built | Only the first small step could be shared, and the window function would get more expensive |
| An overlap of 50 % instead of 75 % | Not built. It would halve what is left of the FFT | The spectrum would get a little noisier, and a short burst between two FFTs would look weaker. The user decided to keep 75 % |

### For the waterfall

One whole picture, in the lab:

| Bins | Before | Two bins at a time | Eight at a time | Chosen: eight at a time, with the coarse row |
|---|---|---|---|---|
| 16,384 | 2.3 ms | 1.6 ms | 1.8 ms | 2.0 ms |
| 65,536 | 16.3 ms | 8.6 ms | 3.5 ms | 2.6 ms |
| 262,144 | 63.8 ms | 32.6 ms | 13.1 ms | 4.8 ms |

Reading faster without the coarse row would be simpler, and a little better at the default size. But the time still grows with the number of bins, and 13 ms would leave hardly anything of a frame while zooming.

**What would be next:** nothing big. The FFT is still the largest part, but takes only 7 to 15 % of a weak GPU. The only simple way to halve it is less overlap.

## Lessons

- **Count the trips to memory.** The old FFT was a textbook one, and its arithmetic was fine. The counters showed that the GPU waited, and that decided the design.
- **Measure each idea on top of the others.** Drawing only new rows looks like a great gain on its own. On top of the coarse row it is a smaller one, and only that number says whether it is worth its code.
- **Measure often enough.** The two small tables of twiddles seemed faster at first. With more rounds, nothing was left of it.
- **Measure where the app really runs.** In the nested display of the UI tests, showing the frames cost more than the app itself.
- **Test the smallest size, not only the usual one.** Both bugs were at the ends of what is possible, 1024 bins and a very high window. Neither showed in the picture.
- **A silent validation proves little.** Vulkan's validation can't see what shaders do with addresses, and one of the bugs would have taken 87 minutes to show.
