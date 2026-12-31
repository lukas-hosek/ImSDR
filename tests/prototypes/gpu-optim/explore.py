# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""Compares ways to calculate the spectrum. Each prints the time for 13.1 ms of signal, its share of the GPU, the
largest error against numpy, and the time of each pass."""
import sys

import lab

PASS = lab.HERE / "shaders" / "Pass.comp"
FIXED = lab.HERE / "shaders" / "FftFixed.comp"
# What the search found, without radix 16, which hardly helps
STAGES = {32: (8, 4), 64: (8, 8), 128: (8, 4, 4), 256: (8, 8, 4), 512: (8, 8, 8)}


def defines(length, columns, stages=None, **more):
	return {**{f"R{index}": radix for index, radix in enumerate(stages or STAGES[length])}, "COLUMNS": columns, **more}


def two_pass(size, columns=(8, 4), subgroup=0, bindings=0, first=None, batch=None, parts=1, pipelined=False,
		halves=({}, {}), **options):
	"""batch: transforms between two barriers. parts: how many workgroups share each row of a batch. pipelined: the
	second half of a batch runs beside the first half of the next one. halves: more options for each half."""
	line = lab.Line(size, parts=parts)
	a = first or 2 ** ((size.bit_length() - 1) // 2)
	b = size // a
	line.buffer("twiddles", lab.two_levels(size) if options.get("LEVELS") else lab.roots(size))
	entries = options.get("WINDOW_TABLE", 0)
	if entries:
		line.buffer("table", lab.window_table(size, entries))
	line.buffer("local_a", lab.roots(a))
	line.buffer("local_b", lab.roots(b))
	batch = max(min(batch or line.count, line.count), parts)
	for index in range(2 if pipelined else 1):
		line.buffer(f"work{index}", bytes=batch * a * (b + options.get("GAP", 0)) * 8)

	def add(last, start, wait):
		work = f"work{start // batch % 2 if pipelined else 0}"
		names = ["ring", work, "sum", "table" if entries else "window"]
		length, other = (b, a) if last else (a, b)
		constants = ["@twiddles", "@local_" + "ab"[last], size, other, start * line.hop, line.hop, lab.RING - 1,
			batch // parts if last else batch, entries / size or 1.0, int(start == 0)]
		if not bindings:
			constants += ["@" + name for name in names]
		bound = [*names, "twiddles", "local_" + "ab"[last]] if bindings > 1 else names if bindings else ()
		line.run_pass(PASS, (other // columns[last], parts if last else batch), constants, subgroup=subgroup,
			bindings=bound, wait=wait, **defines(length, columns[last], LAST=last, BINDINGS=bindings, **{**options, **halves[last]}))

	starts = range(0, line.count, batch)
	if not pipelined:
		for start in starts:
			add(0, start, True)
			add(1, start, True)
		return line
	add(0, 0, True)
	for start in starts:
		has_next = start + batch < line.count
		add(1, start, not has_next)
		if has_next:
			add(0, start + batch, True)
	return line


def low_level(size=16384):
	lab.report("app", lab.app(lab.Line(size)))
	for bindings in (0, 1):
		line = lab.Line(size)
		line.buffer("twiddles", lab.roots(size))
		line.buffer("work0", bytes=lab.WORK * 8)
		line.buffer("work1", bytes=lab.WORK * 8)
		source, target, other = "ring", "work0", "work1"
		length = 1
		while length < size:
			radix = min(16, size // length)
			line.run_pass(FIXED, [(line.count * (size // radix) + 63) // 64], ["@" + source, "@" + target, "@twiddles",
				"@window", size, length, 0, line.hop, lab.RING - 1, size, 1.0], RADIX=radix, FIRST=int(length == 1),
				BINDINGS=bindings, bindings=[source, target, "twiddles", "window"] if bindings else ())
			source, target, other = target, other, target
			length *= radix
		line.run_pass(lab.APP_SHADERS / "AddPower.comp", [(size + 63) // 64], ["@" + source, "@sum", size, line.count, 1])
		lab.report(f"app, preprocessor constants, bindings {bindings}", line)


BEST = dict(bindings=2, POWERS=1, PAIRS=1)


def occupancy(size=16384):
	"""More workgroups for the second half, and both halves side by side"""
	lines = {}
	for batch in (16, 32):
		for parts in (1, 2, 4):
			for pipelined in (False, True):
				lines[f"batch {batch}, parts {parts}, pipelined {pipelined}"] = two_pass(size, batch=batch, parts=parts,
					pipelined=pipelined, **BEST)
	lab.compare(lines)


def best(size, batch_samples=2 ** 18, parts=None, **options):
	"""Everything that helped"""
	first = options.pop("first", min(max(size // 64, 32), 512))
	batch = max(batch_samples // size, 1)
	chosen = dict(bindings=2, POWERS=1, PAIRS=1, LEVELS=1, LOCAL_POWERS=1, WINDOW_TABLE=min(size, 8192),
		columns=(8, 4 if size // first in (32, 256, 512) else 2))
	return two_pass(size, first=first, batch=batch, parts=parts or max(16384 // size, 1), **{**chosen, **options})


SIZES = [2 ** exponent for exponent in range(10, 19)]


def details():
	"""Barriers and twiddles inside of the halves"""
	for size in (1024, 16384, 65536, 262144):
		lab.compare({f"{size}, {options}": best(size, **options) for options in (
			{}, dict(TURNS=1), dict(LOCAL_POWERS=1), dict(TURNS=1, LOCAL_POWERS=1))}, rounds=5)


def batches():
	"""How much is between two barriers, and how many workgroups share a row"""
	for size in SIZES:
		lines = {}
		for samples in (2 ** 17, 2 ** 18, 2 ** 19):
			for parts in (1, 2, 4, 8, 16, 32):
				if size <= samples and parts <= samples // size:
					lines[f"{size}, {samples // 1024}K samples, {parts} parts"] = best(size, samples, parts)
		lab.compare(lines, rounds=3, milliseconds=80)


def ablation():
	"""Without each of the ideas in turn"""
	for size in (1024, 16384, 262144):
		first = 2 ** ((size.bit_length() - 1) // 2)
		lines = {"app": lab.app(lab.Line(size)), "everything": best(size)}
		for title, options in {
			"addresses instead of bindings": dict(bindings=0),
			"two arrays instead of pairs": dict(PAIRS=0),
			"a lookup for each twiddle between": dict(POWERS=0),
			"a lookup for each twiddle inside": dict(LOCAL_POWERS=0),
			"one big table of twiddles": dict(LEVELS=0),
			"the whole window": dict(WINDOW_TABLE=0),
			"64 transforms or more in a batch": dict(batch_samples=2 ** 20),
			"equal halves": dict(first=first),
			"8 values in an invocation": dict(HELD=8),
			"4 columns in the first half": dict(columns=(4, 4 if size == 262144 else 2)),
			"16 columns in both halves": dict(columns=(16, 16)),
			"SIMD16": dict(subgroup=16),
		}.items():
			if title.startswith("16") and size == 262144:
				continue # more shared memory than there is
			lines["without: " + title] = best(size, **options)
		if size == 1024:
			lines.pop("without: SIMD16")
		print(size)
		lab.compare(lines, rounds=5, milliseconds=80)


def final():
	for size in SIZES:
		lab.compare({f"{size}, app": lab.app(lab.Line(size)), f"{size}, everything": best(size)}, rounds=7)


if __name__ == "__main__":
	for name in sys.argv[1:]:
		globals()[name]()
