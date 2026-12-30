# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""Compares the receivers on synthetic signals: weak ones, lost samples, and both at once.

	.venv/bin/python tests/prototypes/ahrpt/compare.py [weak] [losses] [both] [fades] [--jobs 8]

Each line is the share of frames that arrived, of about 1000. "Ideal" knows the place and the phase of every symbol and
which samples are missing, so no receiver without a better decoder can do more. "Rounds": with ImSDR's frame decoder,
which goes over a frame again with the codewords that are solved.
"""
import argparse
import collections
from concurrent.futures import ProcessPoolExecutor

import numba
import numpy as np

import loops
from tests.reference import bitstream, metop_ahrpt
from tests.signals import metop_ahrpt as channel

FRAMES = 258
SAMPLES = 6e6 / channel.SYMBOL_RATE * 16384 / 3  # in a frame


def scenario(kind, es_n0, count, every, seed):
	"""count, every: samples lost at a time, and frames between two losses, on average."""
	rng = np.random.default_rng(seed)
	level = es_n0
	if kind == "fades":
		# Down to 1 dB for some frames, about ten times
		t = np.linspace(0, 1, 2000)
		level = np.maximum(1, es_n0 - 12 * np.clip(np.sin(2 * np.pi * (10 * t + rng.random())) - 0.55, 0, 1))
	signal = channel.transmit(FRAMES, rng, es_n0=level, offset=rng.uniform(-60e3, 60e3), clock_ppm=rng.uniform(-30, 30))
	if count:
		losses = channel.random_losses(signal.x.size, every * SAMPLES, [count], rng)
		signal = channel.drop(signal, [(a, n) for a, n in losses if a > SAMPLES])
	return signal


def decode_ideally(signal, rounds=1):
	"""What a receiver gets that knows the place and the phase of every symbol, and which samples are missing. rounds:
	more than one also uses the codewords that are solved already to solve the others."""
	x = signal.x
	if signal.kept is not None:
		x = np.zeros(signal.kept.size, np.complex64)
		x[signal.kept] = signal.x
	x = x * np.exp(-1j * signal.carrier).astype(np.complex64)
	options = metop_ahrpt.Options(rounds=rounds)
	bank = loops.filter_bank(signal.rate)
	per_bit = (signal.start[-1] - signal.start[0]) / (len(signal.start) - 1) / metop_ahrpt.FRAME_BITS
	good = np.zeros(len(signal.frames), bool)
	for k in range(len(signal.frames) - 1):
		shift = 2 * k % 3
		position = signal.start[k] + (np.arange(5500) * 1.5 - shift) * per_bit
		y = loops.sample(x, bank, position)
		unknown = np.zeros(metop_ahrpt.FRAME_BITS, bool)
		if signal.kept is not None:
			missing = ~signal.kept[np.clip(position.astype(int), 0, signal.kept.size - 1)]
			y[missing] = 0
			bit = np.arange(metop_ahrpt.FRAME_BITS) + shift
			unknown = missing[bit // 3 * 2 + (bit % 3 > 0)]
		soft = metop_ahrpt.soft_bits(y, shift, metop_ahrpt.FRAME_BITS + 32)
		frame = metop_ahrpt.as_frame(
			bitstream.solve_frame(soft, np.packbits(unknown) != 0, rounds=options.rounds))
		good[k] = frame.data is not None and np.array_equal(frame.data, signal.frames[k])
	return good


def job(arguments):
	numba.set_num_threads(2)
	names, *rest = arguments
	signal = scenario(*rest)
	out = {}
	for name in names:
		if name == "ideal":
			good, wrong = decode_ideally(signal), 0
		elif name == "ideal, rounds":
			good, wrong = decode_ideally(signal, 6), 0
		elif name == "loops":
			good, wrong = channel.score(signal, loops.receive(signal.x, signal.rate))
		elif name == "loops, rounds":
			good, wrong = channel.score(signal, loops.receive(signal.x, signal.rate, solver=True))
		elif name == "fast loops":
			good, wrong = channel.score(signal, loops.receive(signal.x, signal.rate, timing_bandwidth=5e-3,
				carrier_bandwidth=1e-2))
		else:  # "anchors", or with other options: "anchors window=64, equalizer=0"
			options = metop_ahrpt.Options(**eval(f"dict({name[8:]})"))
			frames = metop_ahrpt.receive(signal.x, signal.rate, options)
			good, wrong = channel.score(signal, [frame.data for frame in frames if frame.data is not None])
		out[name] = good[:-1].sum(), wrong
	return tuple(rest[:4]), len(signal.frames) - 1, out


def run(title, cases, names, jobs, repeats=4):
	print(f"\n{title}\n{'':34s}" + "".join(f"{name[-13:]:>14s}" for name in names))
	sums, totals = collections.defaultdict(collections.Counter), collections.Counter()
	work = [(names, *case, seed) for case in cases for seed in range(repeats)]
	with ProcessPoolExecutor(jobs) as pool:
		for case, total, out in pool.map(job, work):
			totals[case] += total
			for name, (good, wrong) in out.items():
				sums[case][name] += good
				sums[case][name, "wrong"] += wrong
	for case in cases:
		kind, es_n0, count, every = case
		text = f"{es_n0:4.1f} dB" + (f", {count} lost every {every} frames" if count else "")
		print(f"{text:34s}" + "".join(f"{100 * sums[case][name] / totals[case]:12.1f} %" +
			("!" * bool(sums[case][name, "wrong"])) for name in names))


def main():
	parser = argparse.ArgumentParser(description="Compares the receivers of Metop's AHRPT on synthetic signals")
	parser.add_argument("tests", nargs="*", default=["weak", "losses", "both", "fades"])
	parser.add_argument("--jobs", type=int, default=8)
	parser.add_argument("--names", nargs="*", default=["ideal", "ideal, rounds", "loops", "loops, rounds", "anchors"])
	arguments = parser.parse_args()
	cases = {
		"weak": ("Weak signals", [("weak", e, 0, 0) for e in (3.8, 4.0, 4.2, 4.4, 4.6, 5.0, 8.0)]),
		"losses": ("Lost samples, strong signal", [("losses", 10.0, n, 8)
			for n in (1, 2, 3, 5, 18, 100, 500, 1000, 1500, 5000, 30000)]),
		"both": ("Lost samples, weak signal", [("both", e, n, 8)
			for e in (4.5, 5.0, 6.0) for n in (1, 5, 100, 1000, 5000)]),
		"fades": ("Fades down to 1 dB, and lost samples", [("fades", e, n, 8)
			for e in (6.0, 8.0) for n in (0, 1, 100, 5000)]),
	}
	for test in arguments.tests:
		run(*cases[test], arguments.names, arguments.jobs)


if __name__ == "__main__":
	main()
