# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""How weak or how short a signal may be until variants of the carrier search miss it: carrier.py [seeds]. For each
signal and variant: how often the best candidate and how often one of the first three is right, and how far the right
line stands above the highest one elsewhere, in dB (median, and the lowest of all seeds)."""
import sys
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).parents[3]))
from tests.reference import metop_ahrpt
from tests.signals import metop_ahrpt as signals

RATE = metop_ahrpt.HALF_RATE
REACH = 250e3
COUNT = 349_525
OFFSET = 120e3

SIGNALS = {"3.8 dB": {"es_n0": 3.8}, "2 dB": {"es_n0": 2.0}, "0 dB": {"es_n0": 0.0},
	"2.4 MS/s, 4.8 dB": {"es_n0": 4.8, "span": "rtl-2.4"}, "2.4 MS/s, 2 dB": {"es_n0": 2.0, "span": "rtl-2.4"},
	"a tenth, 5 dB": {"es_n0": [-30] * 5 + [5, 5] + [-30] * 8},
	"a twentieth, 5 dB": {"es_n0": [-30] * 10 + [5, 5] + [-30] * 18},
	"a tenth, 2.4 MS/s, 6 dB": {"es_n0": [-30] * 5 + [6, 6] + [-30] * 8, "span": "rtl-2.4"},
	"5 dB, 30 Hz phase noise, 3 kHz/s": {"es_n0": 5.0, "linewidth": 30.0, "drift": -3000.0}}


def halfband(taps):
	"""Least squares: flat up to 1 MHz, and nothing of what is folded onto that"""
	k = np.arange(1, taps // 2 + 1, 2)
	f = np.linspace(0, 1.0e6 / RATE, 200)
	c = np.linalg.lstsq(2 * np.cos(2 * np.pi * np.outer(f, k)), np.full(f.size, 0.5), rcond=None)[0]
	h = np.zeros(taps)
	h[taps // 2] = 0.5
	h[taps // 2 + k] = h[taps // 2 - k] = c
	return h


def search(x, size, hop, taps=0):
	"""taps: of the filter before every second value of the fourth power is left out; 1 for none"""
	rate, raised = RATE, x ** 4
	if taps:
		raised, rate = (np.convolve(raised, halfband(taps), "same") if taps > 1 else raised)[::2], RATE / 2
	shape = np.hanning(size + 1)[:-1]
	step = int(size * hop)
	starts = np.arange(0, raised.size - size + 1, step)
	power = sum(np.abs(np.fft.fft(raised[s:s + size] * shape)) ** 2 for s in starts)
	line = np.fft.fftfreq(size, 1 / size)
	return line * rate / size, np.where(np.abs(line * rate / size) <= 4 * REACH, power, 0)


VARIANTS = {"now: 32768": (32768, 0.5), "32768, hop 3/4": (32768, 0.75), "16384": (16384, 0.5), "8192": (8192, 0.5),
	"half, 11 taps, 16384": (16384, 0.5, 11), "half, 7 taps, 16384": (16384, 0.5, 7),
	"half, no filter, 16384": (16384, 0.5, 1), "half, 11 taps, 8192": (8192, 0.5, 11),
	"half, 7 taps, 8192": (8192, 0.5, 7), "half, 11 taps, 4096": (4096, 0.5, 11), "half, 11 taps, 2048": (2048, 0.5, 11),
	"half, 11 taps, 8192, hop 5/8": (8192, 0.625, 11)}


def run(job):
	name, seed = job
	signal = signals.transmit(36, np.random.default_rng(seed), offset=OFFSET, **SIGNALS[name])
	per_half = signal.rate / RATE
	x = metop_ahrpt.interpolate(signal.x, metop_ahrpt.resampling_bank(signal.rate), np.arange(COUNT) * per_half)
	x = x / np.sqrt(np.mean(np.abs(x) ** 2))
	results = []
	for variant in VARIANTS.values():
		frequency, power = search(x, *variant)
		# The carrier drifts by a few hundred Hz in the window, four times as far in the fourth power
		near = np.abs(frequency - 4 * OFFSET) < 2500
		right = power[near].max()
		found = []
		rest = power.copy()
		for _ in range(3):
			peak = int(np.argmax(rest))
			found.append(bool(near[peak]))
			rest[np.abs(frequency - frequency[peak]) < 2.5 * abs(frequency[1])] = 0
		results.append((found[0], any(found), 10 * np.log10(right / power[~near].max())))
	return name, results


if __name__ == "__main__":
	seeds = int(sys.argv[1]) if len(sys.argv) > 1 else 24
	jobs = [(name, seed) for name in SIGNALS for seed in range(seeds)]
	with ProcessPoolExecutor(8) as executor:
		found = list(executor.map(run, jobs))
	for name in SIGNALS:
		print(f"\n{name:34}{'first':>8}{'of three':>10}{'above':>9}{'lowest':>9}")
		of_signal = np.array([results for other, results in found if other == name])
		for variant, rows in zip(VARIANTS, of_signal.transpose(1, 0, 2)):
			print(f"  {variant:32}{rows[:, 0].mean():8.0%}{rows[:, 1].mean():10.0%}{np.median(rows[:, 2]):9.1f}"
				f"{rows[:, 2].min():9.1f}")
