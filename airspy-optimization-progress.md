# Airspy thread: optimization progress

The goal: less CPU time in the realtime thread `airspy usb`, with the same samples coming out of it.

**Now:** setting up the profile of the thread.

## Test bed

Core i7-5820K (Haswell-E, 6 cores at 3.4 to 3.6 GHz, AVX2 and FMA), governor `performance`, GCC 13.3, `-O3`. Airspy R2 at 10 MS/s, which is 20 million real samples a second with 12 bits each.

## Hotspots

Not measured yet.

## Optimizations

None yet.

## Log

- Branch `airspy-optim` created. In the app, with three AM radios, the thread took 13.0 % of a core (`top`, 10 s).
