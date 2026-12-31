# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""The app's FFT from before the optimization, at all sizes: lab time for 13.1 ms of signal at 20 MS/s, and the share of
the GPU that it needs"""
import lab

for exponent in range(10, 19):
	lab.report(f"app, {2 ** exponent}", lab.app(lab.Line(2 ** exponent)))
_, text = lab.report("app, 16384, with counters", lab.app(lab.Line(16384)), counters=True)
print("\n".join(row for row in text.splitlines() if row.startswith(("pipeline", "counters"))))
