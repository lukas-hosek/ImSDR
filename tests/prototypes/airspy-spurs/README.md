# Prototypes for the Airspy's spur suppression

They measured what [airspy-spur-suppression-architecture.md](../../../docs/airspy-spur-suppression-architecture.md) says, with a 50 Ω terminator on the antenna port. The recordings go into `/dev/shm/airspy-spurs`, about 0.7 GB.

| File | What it does |
|---|---|
| `r2.py` | Raw samples from the Airspy, through libairspy |
| `record.py` | Records what the experiments need: every rate in both states of the ADC's clock, four gains, and losses that it forces by stopping itself. `record.py losses` records only the last |
| `try_all.py` | The experiments, one per call: `try_all.py levels rate12_1 12`. The algorithm is `tests/reference/pattern_suppressor.py`, which the C++ code is checked against |
| `Cost.cpp` | What it costs in C++ |
