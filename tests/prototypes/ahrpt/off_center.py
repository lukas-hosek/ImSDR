# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""What the decoder gets through a narrow span when the SDR isn't tuned to the middle of the signal: the share of the
frames, and the SNR that it reads. Under a minute with 14 jobs."""
import argparse
import sys
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

import numba
import numpy as np

sys.path.insert(0, str(Path(__file__).parents[3]))
from tests.reference import metop_ahrpt
from tests.signals import metop_ahrpt as channel

FRAMES = 66
LEVELS = 5.5, 7, 10, 16.5  # dB, that the signal has with its full width
CASES = {"rtl-2.88": (0, 200, 400, 600, 800), "rtl-2.4": (0, 100, 200, 300, 400, 600), "2.4": (0,), "2.33": (0,),
	"2.2": (0,), "2.0": (0,), "1.8": (0,)}  # the spans of narrow(), and kHz beside the signal


def job(arguments):
	numba.set_num_threads(2)
	span, beside, es_n0, seed = arguments
	signal = channel.transmit(FRAMES, np.random.default_rng(seed), es_n0=es_n0, offset=20e3 + beside * 1e3, span=span)
	mixer = np.exp(-2j * np.pi * beside * 1e3 / signal.rate * np.arange(signal.x.size))
	frames = metop_ahrpt.receive((signal.x * mixer).astype(np.complex64), signal.rate)
	decoded = [frame for frame in frames if frame.data is not None]
	good, wrong = channel.score(signal, [frame.data for frame in decoded])
	return good[:-1].mean(), wrong, np.median([frame.es_n0 for frame in decoded]) if decoded else np.nan


def main():
	parser = argparse.ArgumentParser(description=__doc__)
	parser.add_argument("--jobs", type=int, default=14)
	parser.add_argument("--repeats", type=int, default=2)
	arguments = parser.parse_args()
	cases = [(span, beside) for span, all_beside in CASES.items() for beside in all_beside]
	work = [(*case, level, seed) for case in cases for level in LEVELS for seed in range(arguments.repeats)]
	with ProcessPoolExecutor(arguments.jobs) as pool:
		results = np.array(list(pool.map(job, work))).reshape(len(cases), len(LEVELS), arguments.repeats, 3)
	print(f"{'':20s}" + "".join(f"{level:12.1f} dB" for level in LEVELS))
	for (span, beside), row in zip(cases, results):
		print(f"{span:9s}{beside:4d} kHz   " + "".join(f"{100 * cell[:, 0].mean():5.0f} % {cell[:, 2].mean():5.1f} "
			+ ("!" if cell[:, 1].any() else " ") for cell in row))


if __name__ == "__main__":
	main()
