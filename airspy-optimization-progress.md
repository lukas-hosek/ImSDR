# Airspy thread: optimization progress

The goal: less CPU time in the realtime thread `airspy usb`, with the same samples coming out of it.

**Now:** building a harness that measures the variants for hotspot 1.

## Test bed

- Core i7-5820K (Haswell-E, 6 cores at 3.1 to 3.6 GHz, AVX2 and FMA), governor `performance`, GCC 13.3, `-O3`
- Airspy R2 at 10 MS/s: 20 million real samples a second with 12 bits each, in 203 transfers of 98,304 samples a second
- **Live:** `imsdr_airspy_tool` receives with the real device. `perf stat` counts the CPU time of the thread for 18 s, and `perf record` says where it goes

## Hotspots

Live baseline: the thread needs **14.3 % of a core**, or 446 million cycles a second. For more than half of the cycles, the CPU is stalled.

| # | Hotspot | Share of the thread | Of a core | State |
|---|---|---|---|---|
| 1 | `RealToIqConverter::Process`: real samples to IQ | 82.6 % | 11.8 % | working on it |
| 2 | libairspy: unpacks 12-bit samples, with scalar code | 7.9 % | 1.13 % | |
| 3 | libairspy: makes them signed 16-bit samples, a second pass | 3.1 % | 0.44 % | |
| 4 | `MeasureLevel`: level at the device's converter, a third pass | 2.9 % | 0.42 % | |
| – | Kernel: waking up, context switches | 2.9 % | 0.41 % | can't be avoided: 203 transfers a second |
| – | Everything else: block pool, queues, timestamps | 0.6 % | 0.08 % | not worth it |

**Why hotspot 1 is slow:** the filter has 56 coefficients, and calculates 8 results at a time by adding up 56 products in one register. Each addition waits for the one before, which takes 5 cycles on Haswell: 56 × 5 = 280 cycles for 8 results, and 1.25 million times that a second is 10.3 % of a core. The CPU could start two such operations in each cycle.

## Optimizations

None measured yet.

## Log

- Branch `airspy-optim` created. In the app, with three AM radios, the thread took 13.0 % of a core (`top`, 10 s).
- Profiled the thread with the real device.
