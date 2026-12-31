# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""Compares the waterfall that the GPU draws with numpy, on the installed GPU and on a driver for the CPU"""
from dataclasses import replace

import numpy as np

from .reference import waterfall
from .reference.waterfall import Line, View

CENTRE = 100e6
RATE = 2e6
FULL = View(800, 100, CENTRE - RATE / 2, CENTRE + RATE / 2)


def noise(count, size=4096, centre=CENTRE, rate=RATE, seed=1):
	"""Lines with levels between -130 and -10 dB"""
	random = np.random.default_rng(seed)
	return [Line((10 ** random.uniform(-13, -1, size)).astype(np.float32), centre, rate) for _ in range(count)]


def run(run_gpu, lines, view, lines_per_row=1, draw_each=False):
	"""The picture that the GPU draws, like that of waterfall.draw()"""
	data = b"".join(np.array([line.centre, line.rate, len(line.power)]).tobytes() + line.power.tobytes()
		for line in lines)
	pixels = run_gpu("waterfall", np.frombuffer(data, np.uint8), np.uint32, lines_per_row=lines_per_row,
		draw_each=int(draw_each), width=view.width, height=view.height, lowest=repr(view.lowest),
		highest=repr(view.highest), min_db=view.min_db, max_db=view.max_db).astype(int)
	# The tool gives colour n the value n, and the background a value above
	return np.where(pixels < 256, pixels, waterfall.BACKGROUND).reshape(view.height, view.width)


def check(run_gpu, lines, view, lines_per_row=1):
	result = run(run_gpu, lines, view, lines_per_row)
	assert_equal(result, waterfall.draw(lines, view, lines_per_row))
	return result


def assert_equal(result, expected):
	assert np.array_equal(result == waterfall.BACKGROUND, expected == waterfall.BACKGROUND)
	difference = np.abs(result - expected)
	# A level right between two colours may be rounded to either
	print(f"{np.count_nonzero(difference)} of {difference.size} pixels differ")
	assert difference.max() <= 1
	assert np.mean(difference != 0) < 0.02


def test_whole_span(run_gpu):
	result = check(run_gpu, noise(100), FULL)
	assert len(np.unique(result)) > 100


def test_fewer_rows_than_pixels(run_gpu):
	result = check(run_gpu, noise(10), FULL)
	assert np.all(result[:10] != waterfall.BACKGROUND)
	assert np.all(result[10:] == waterfall.BACKGROUND)


def test_higher_than_the_history(run_gpu):
	"""The history has at most 4096 rows, but a window across several screens can be higher"""
	check(run_gpu, noise(20), View(100, 5000, FULL.lowest, FULL.highest))


def test_zoomed_in(run_gpu):
	"""Bins wider than a pixel"""
	check(run_gpu, noise(30), View(801, 40, CENTRE + 123_456, CENTRE + 123_456 + 60_000))


def test_wide_pixels(run_gpu):
	"""Pixels of 17 to 330 bins that begin and end anywhere, with a single strong bin in some of them"""
	size = 262_144
	random = np.random.default_rng(3)
	lines = noise(6, size)
	for line in lines:
		line.power *= 1e-4
		line.power[random.integers(0, size, 400)] = 1e-2
	for width, visible in [(797, 1), (1601, 0.37), (1999, 0.13)]:
		lowest = CENTRE - RATE / 2 * visible + 321
		check(run_gpu, lines, View(width, 6, lowest, lowest + RATE * visible))


def test_wide_pixels_of_short_rows(run_gpu):
	"""The smallest transform fills only half of the shader's workgroup"""
	for size in (1024, 2048):
		for width in (10, 23, 60):
			check(run_gpu, noise(20, size), replace(FULL, width=width, height=20))


def test_short_rows_leave_the_oldest_one_intact(run_gpu):
	"""The memory is full of long rows, and 64 short ones take exactly the place of the first of them"""
	lines = noise(1, 65_536) * 2048 + noise(1, 1024) * 64
	first_bins = View(120, 2047 + 64, FULL.lowest, FULL.lowest + 1200 * RATE / 65_536)
	check(run_gpu, lines, first_bins)


def test_more_than_the_span(run_gpu):
	result = check(run_gpu, noise(30), View(1000, 40, CENTRE - RATE, CENTRE + RATE))
	assert np.all(result[:30, 251:749] != waterfall.BACKGROUND)


def test_levels(run_gpu):
	lines = noise(30)
	for min_db, max_db in [(-160, 20), (-90, -70)]:
		check(run_gpu, lines, replace(FULL, min_db=min_db, max_db=max_db))


def test_old_rows_move_with_the_axis(run_gpu):
	"""A tone keeps its place on the axis while the centre moves below it"""
	tone = CENTRE + 100_000
	size = 4096
	lines = []
	for centre in CENTRE + np.array([0, 50_000, -300_000, 5e9]):
		power = np.full(size, 1e-10, np.float32)
		position = round((tone - centre) / RATE * size) + size // 2
		if 0 <= position < size:
			power[position] = 1e-4
		lines.append(Line(power, centre, RATE))
	result = check(run_gpu, lines, replace(FULL, height=4))
	expected = int((tone - FULL.lowest) / RATE * FULL.width)
	assert np.all(result[0] == waterfall.BACKGROUND)
	for row in result[1:]:
		assert abs(int(row.argmax()) - expected) <= 1


def test_sizes_and_rates_side_by_side(run_gpu):
	lines = [*noise(5, 1024), *noise(5, 262_144), *noise(5, 2048, rate=500_000), *noise(5, 65_536, CENTRE + 7e5)]
	check(run_gpu, lines, replace(FULL, height=20))


def test_a_row_keeps_the_strongest_line(run_gpu):
	# The last row is still incomplete, and the one before was ended by a retune
	lines = [*noise(10), *noise(6, centre=CENTRE + 1e5, seed=2)]
	result = check(run_gpu, lines, replace(FULL, height=8), lines_per_row=4)
	assert np.count_nonzero(result[:, 400] != waterfall.BACKGROUND) == 5


def test_drawn_after_every_line(run_gpu):
	"""More lines than the picture has rows, with several in each row and a retune"""
	lines = [*noise(70), *noise(50, centre=CENTRE + 1e5, seed=2)]
	view = replace(FULL, height=30)
	assert_equal(run(run_gpu, lines, view, 3, draw_each=True), waterfall.draw(lines, view, 3))


def test_old_rows_leave_a_picture_that_is_drawn_after_every_line(run_gpu):
	"""The memory has room for 512 rows of this size, fewer than the picture"""
	lines = noise(3, 262_144) * 180
	view = View(60, 530, CENTRE - 10_000, CENTRE + 10_000)
	result = run(run_gpu, lines, view, draw_each=True)
	assert np.all(result[512:] == waterfall.BACKGROUND)
	assert_equal(result[:512], waterfall.draw(lines, view)[:512])


def test_longer_than_the_memory(run_gpu):
	"""The oldest rows go, and the others stay intact where the memory starts again from the beginning"""
	# 2048 rows of 65536 bins fit. The short ones leave a gap that a long one doesn't fit into.
	long, short = noise(2, 65_536), noise(3, 1024)
	lines = [*(long[0:1] * 2000), *([*short, *long] * 250)]
	view = View(60, 2800, CENTRE - 10_000, CENTRE + 10_000)
	result = run(run_gpu, lines, view)
	kept = np.count_nonzero(result[:, 0] != waterfall.BACKGROUND)
	assert 2048 + 750 - 15 < kept < 2048 + 750
	expected = waterfall.draw(lines, view)
	assert_equal(result[:kept], expected[:kept])
