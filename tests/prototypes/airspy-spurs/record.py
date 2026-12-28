# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""Records what the other scripts need, with a 50 ohm terminator on the antenna port. About 20 s."""
import os
import subprocess
import sys

import numpy as np

from r2 import R2, save


def strongest_state(samples, period):
	pattern = samples[:len(samples) // period * period].reshape(-1, period).mean(0)
	return round(float(np.abs(np.fft.rfft(pattern))[1:-1].max() / period * 2), 1)


def pauses(r2):
	"""Stops this program now and then. The PC then takes no samples from USB, and the Airspy's buffer overflows."""
	me = os.getpid()
	script = f"sleep 0.5; for i in 10 12 15 20 10 12 15 20; do kill -STOP {me}; sleep 0.$i; kill -CONT {me}; sleep 0.15; done"
	subprocess.Popen(["sh", "-c", script])


def record_all(r2):
	for rate, period in ((12, 6), (10, 4), (6, 12)): # both states of the ADC's clock, at the lowest gain
		states = {}
		for _ in range(8):
			r2.set_rate(rate)
			state = strongest_state(r2.record(0.1), period)
			if all(abs(state - other) > 0.15 for other in states) and len(states) < 2:
				states[state] = 1
				save(f"rate{rate}_{len(states)}", r2.record(1.2))
		print(rate, "MS/s, strongest line in steps of the ADC:", list(states))
	r2.set_rate(12)
	r2.tune(101.3e6) # so that no harmonic of the crystal lies at a whole MHz
	for name, gains in (("lowest", (0, 0, 0)), ("medium", (8, 8, 8)), ("high", (14, 12, 9)), ("highest", (14, 12, 15))):
		r2.set_gains(*gains)
		save(name, r2.record(1.5))


def record_losses(r2):
	r2.set_gains(8, 8, 8)
	r2.tune(101.3e6)
	save("losses", r2.record(2.2, pauses))
	print("libairspy lost:", r2.reported)


with R2(12) as r2:
	if "losses" not in sys.argv:
		record_all(r2)
	record_losses(r2)
