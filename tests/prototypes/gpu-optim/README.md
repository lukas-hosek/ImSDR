# Prototypes for the optimization of the GPU side

They found where the time goes on a laptop with Intel's integrated GPU, and compared ways to calculate the spectrum and to draw the waterfall. What came out of it is in [the postmortem](../../../docs/gpu-optim-postmortem.md). "The app's own FFT" in them is the one from before the optimization, whose shaders are kept here as `shaders/Fft.comp` and `shaders/AddPower.comp`. `imsdr_benchmark gpu` measures the one that the app has now.

The lab first has to be built, from the repository root:
```sh
mkdir -p build/gpu-optim
g++ -std=c++23 -O2 tests/prototypes/gpu-optim/Lab.cpp -lvulkan -o build/gpu-optim/lab
```
The GPU's counters, and `app_gpu.py`, need these settings of the kernel. With them, every program can watch what the others do on the CPU and the GPU, but no more than how much:
```sh
sudo sysctl dev.i915.perf_stream_paranoid=0 kernel.perf_event_paranoid=0
```

| File | What it does |
|---|---|
| `Lab.cpp` | Runs any series of compute shaders, and times each on the GPU, also with its performance counters |
| `lab.py` | Describes a series to the lab, and compares the result with numpy |
| `baseline.py` | The app's FFT from before the optimization, at all sizes |
| `explore.py` | Whole ways to calculate the spectrum |
| `search.py` | All shapes of the two halves of the transform |
| `waterfall.py` | Ways to draw the waterfall |
| `app_gpu.py` | The load of the whole app: GPU, clock, power and memory. It opens the app on the user's own display, as showing the frames in a nested one costs more than the app itself |
