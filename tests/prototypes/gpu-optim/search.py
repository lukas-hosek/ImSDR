# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""Tries all shapes of workgroups and orders of radices for both halves of the transform, of each length. The time is
that of the half alone, the best of some rounds, for 13.1 ms of signal."""
import itertools
import re
import sys

import explore

TABLES = dict(bindings=2, POWERS=1, PAIRS=1, WINDOW_TABLE=8192, LEVELS=1)
OTHER = 128


def orders(length, held):
	"""Of two or three radices, as Pass.comp has them"""
	radices = (2, 4, 8, 16) if held == 16 else (2, 4, 8)
	for count in (2, 3):
		for order in itertools.product(radices, repeat=count):
			product = 1
			for radix in order:
				product *= radix
			if product == length and min(order) > (2 if length > 64 and count == 3 and held == 16 else 1):
				yield order


def search(last, length, rounds=2):
	size = length * OTHER
	batch = min(2 ** 18 // size, 64)
	results = []
	for held, columns, subgroup in itertools.product((16, 8), ((2, 4, 8) if last else (4, 8, 16)), (8, 16)):
		if length // held * columns < subgroup or length // held * columns > 1024 or length * columns > 4096:
			continue
		for order in orders(length, held):
			half = dict(stages=order, HELD=held)
			halves = ({}, half) if last else (half, {})
			line = explore.two_pass(size, first=OTHER if last else length, batch=batch, parts=min(4, batch),
				columns=(8, columns) if last else (columns, 4), halves=halves, subgroup=subgroup, **TABLES)
			best = 1e9
			for _ in range(rounds):
				_, text, error = line.run(60)
				assert error < 1e-6, (order, error)
				times = [float(value) for value in re.findall(r"^time Pass\S+ (\S+)", text, re.M)]
				best = min(best, sum(times[last::2]))
			results.append((best, held, columns, subgroup, order))
	print(f"\n{'last' if last else 'first'} half, {length} points")
	for best, held, columns, subgroup, order in sorted(results)[:8]:
		print(f"  {best:.3f} ms  held {held:2}, columns {columns:2}, SIMD{subgroup:<2}  {order}", flush=True)


if __name__ == "__main__":
	for length in map(int, sys.argv[1:] or ("32", "64", "128", "256", "512")):
		for last in (0, 1):
			search(last, length)
