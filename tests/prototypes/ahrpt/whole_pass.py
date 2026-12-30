# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""Decodes a whole recording of a pass with both receivers, in parallel, and compares what they get.

	.venv/bin/python tests/prototypes/ahrpt/whole_pass.py RECORDING.cs8 [--lose 1 1000] [--noise 6] [--output FILE.cadu]

The counters in the frames tell how many were sent. Each job needs up to 2.5 GB of memory. The loops have to find the
signal again in each piece of 5 s. The other receiver begins afresh in each window anyway.
"""
import argparse
import collections
import os

# Before numpy is imported: there are as many jobs as cores already
os.environ["OPENBLAS_NUM_THREADS"] = "1"

from concurrent.futures import ProcessPoolExecutor

import numba
import numpy as np

import decode
import loops
from tests.reference import metop_ahrpt
from tests.signals import metop_ahrpt as channel

RATE = 6e6
OVERLAP = 0.1  # s


def job(arguments):
	numba.set_num_threads(1)
	path, start, seconds, lose, every, noise, with_loops, seed = arguments
	x = decode.read_cs8(path, start, int((seconds + OVERLAP) * RATE), RATE)
	rng = np.random.default_rng((seed, int(start * 10)))
	if noise:
		sigma = np.sqrt(np.mean(np.abs(x) ** 2) / 2 * (10 ** (noise / 10) - 1))
		x = x + (sigma * (rng.standard_normal(x.size, np.float32) + 1j * rng.standard_normal(x.size, np.float32)))
		x = x.astype(np.complex64)
	if lose:
		kept = np.ones(x.size, bool)
		for first, count in channel.random_losses(x.size, every * RATE, lose, rng):
			kept[first:first + count] = False
		x = x[kept]
	frames = metop_ahrpt.receive(x, RATE)
	good = [(start + frame.where / RATE, frame.data.tobytes()) for frame in frames if frame.data is not None]
	others = [frame.tobytes() for frame in loops.receive(x, RATE, solver=True)] if with_loops else []
	return start, good, others, np.nanmedian([f.es_n0 for f in frames]) if frames else np.nan


def is_plausible(frame):
	"""Metop's version and spacecraft, and a channel that it uses."""
	return frame[4] >> 6 == 1 and ((frame[4] & 63) << 2 | frame[5] >> 6) in (11, 12, 13) \
		and frame[5] & 63 in (3, 9, 10, 12, 15, 24, 27, 29, 34, 63)


def main():
	parser = argparse.ArgumentParser(description="Decodes a whole pass of Metop with both receivers")
	parser.add_argument("recording", help="8-bit I and Q at 6 MS/s")
	parser.add_argument("--start", type=float, default=0, help="seconds")
	parser.add_argument("--end", type=float)
	parser.add_argument("--lose", type=int, nargs="*", help="samples that are cut out at a time, one of these numbers")
	parser.add_argument("--every", type=float, default=0.1, help="seconds between two losses, on average")
	parser.add_argument("--noise", type=float, default=0, help="dB by which the level rises with noise that is added")
	parser.add_argument("--only-anchors", action="store_true")
	parser.add_argument("--seed", type=int, default=0, help="for other losses and other noise")
	parser.add_argument("--jobs", type=int, default=12)
	parser.add_argument("--output", help="writes the good frames, derandomized and corrected")
	arguments = parser.parse_args()
	end = arguments.end or os.path.getsize(arguments.recording) / 2 / RATE
	seconds = 5
	work = [(arguments.recording, start, seconds, arguments.lose, arguments.every, arguments.noise,
		not arguments.only_anchors, arguments.seed) for start in np.arange(arguments.start, end - 0.5, seconds)]
	mine, others, rows = {}, set(), []
	with ProcessPoolExecutor(arguments.jobs) as pool:
		for start, good, more, es_n0 in pool.map(job, work):
			before = len(mine), len(others)
			for where, frame in good:
				mine.setdefault(frame, where)
			others.update(frame for frame in more if is_plausible(frame))
			rows.append((start, es_n0, len(mine) - before[0], len(others) - before[1]))
	print("   from      Es/N0   anchors   loops   of about", round(seconds * 427.25))
	for start, es_n0, a, b in rows:
		if a < seconds * 427.25 * 0.995 or start % 100 == 0:
			print(f"{start:6.0f} s {es_n0:7.1f} dB {a:8d} {b:8d}")
	odd = [frame for frame in mine if not is_plausible(frame)]
	counters = collections.defaultdict(list)
	for frame in mine:
		counters[frame[5] & 63].append(int.from_bytes(frame[6:9]))
	sent = max(1, sum(max(c) - min(c) + 1 for c in counters.values()))
	print(f"Anchors: {len(mine)} frames, {len(odd)} of them implausible, of {sent} sent between the first and the last "
		f"({100 * len(mine) / sent:.2f} %). Loops: {len(others)}, {len(others - mine.keys())} of which the others lack")
	if arguments.output:
		with open(arguments.output, "wb") as file:
			file.writelines(sorted(mine, key=mine.get))


if __name__ == "__main__":
	main()
