# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""Compares the constellation that the GPU draws with numpy, on the installed GPU and on a driver for the CPU"""
import numpy as np

from .reference import constellation
from .reference.constellation import View

CLEAR = None  # in a list of batches
LEVEL = 8192


def qpsk(count, noise=0.1, seed=1):
	"""Symbols with noise, as 16-bit integers"""
	random = np.random.default_rng(seed)
	symbols = random.choice([-1, 1], (count, 2)) + noise * random.standard_normal((count, 2))
	return np.clip(np.round(symbols * LEVEL), -32768, 32767).astype(np.int16)


def dots(*places):
	"""Symbols at these places, in shares of the reach"""
	return np.round(np.array(places) * View.reach).astype(np.int16).reshape(-1, 2)


def run(run_gpu, batches, view, draw_each=False):
	"""The picture that the GPU draws, like that of constellation.draw()"""
	data = b"".join(np.int32(-1).tobytes() if batch is CLEAR else np.int32(len(batch)).tobytes() + batch.tobytes()
		for batch in batches)
	opacities = {f"opacity{age}": value for age, value in enumerate(view.opacities)}
	pixels = run_gpu("constellation", np.frombuffer(data, np.uint8), np.uint8, size=view.size, reach=view.reach,
		dot_size=view.dot_size, color=view.color, draw_each=int(draw_each), **opacities)
	return pixels.reshape(view.size, view.size, 4).astype(int)


def check(run_gpu, batches, view, draw_each=False):
	result = run(run_gpu, batches, view, draw_each)
	begin = max((index + 1 for index, batch in enumerate(batches) if batch is CLEAR), default=0)
	difference = np.abs(result - constellation.draw(batches[begin:], view))
	print(f"{np.count_nonzero(difference)} of {difference.size} values differ")
	# A value right between two may be rounded to either
	assert difference.max() <= 1
	assert np.mean(difference != 0) < 0.01
	return result


def test_four_batches(run_gpu):
	result = check(run_gpu, [qpsk(512, seed=seed) for seed in range(4)], View(306))
	assert result[:, :, 3].max() == 255
	# All dots are near the four places of the symbols
	assert not np.any(result[148:158, :, 3]) and not np.any(result[:, 148:158, 3])


def test_noise_without_a_signal(run_gpu):
	"""Dots everywhere, also beyond the edges"""
	random = np.random.default_rng(2)
	batches = [np.clip(random.normal(0, 7000, (512, 2)), -32768, 32767).astype(np.int16) for _ in range(4)]
	check(run_gpu, batches, View(306))


def test_sizes(run_gpu):
	for size, dot_size in [(1, 1.6), (63, 1.0), (64, 0.3), (65, 2.0), (459, 2.4), (612, 3.2)]:
		check(run_gpu, [qpsk(300), qpsk(100, seed=2)], View(size, dot_size=dot_size))


def test_reach(run_gpu):
	for reach in (4000, 9000, 40000):
		check(run_gpu, [qpsk(512)], View(200, reach=reach))


def test_a_dot_is_where_it_belongs(run_gpu):
	"""The real part goes to the right, and the imaginary part upwards"""
	result = check(run_gpu, [dots((0.5, 0.25))], View(80, dot_size=2, opacities=(1, 1, 1, 1)))
	assert np.argwhere(result[:, :, 3]).tolist() == [[29, 59], [29, 60], [30, 59], [30, 60]]
	assert np.all(result[29:31, 59:61, 3] >= 254)


def test_dots_at_the_edges(run_gpu):
	"""Those that lie partly outside are cut off, and those outside aren't drawn"""
	places = [(x, y) for x in (-1, 0, 0.99, 1, 1.001, 1.5) for y in (-1.9, -1, -0.99, 0, 1)]
	result = check(run_gpu, [dots(*places)], View(100, dot_size=3))
	assert np.any(result[0, :, 3]) and np.any(result[-1, :, 3])
	assert np.any(result[:, 0, 3]) and np.any(result[:, -1, 3])


def test_ages(run_gpu):
	"""Each batch has its own opacity, and the fifth one isn't shown"""
	places = [(-0.8, 0), (-0.4, 0), (0, 0), (0.4, 0), (0.8, 0)]
	view = View(100, dot_size=4, opacities=(0.9, 0.5, 0.25, 0.2))
	result = check(run_gpu, [dots(place) for place in places], view)
	assert result[50, [10, 30, 50, 70, 90], 3].tolist() == [0, 51, 64, 128, 230]


def test_dots_over_one_another(run_gpu):
	result = check(run_gpu, [dots((0, 0)), dots((0, 0), (0, 0))], View(20, dot_size=2, opacities=(0.5, 0.5, 0, 0)))
	assert result[10, 10, 3] == round(255 * (1 - 0.5 ** 3))


def test_all_symbols_at_one_place(run_gpu):
	"""The sums don't overflow"""
	batch = np.zeros((4096, 2), np.int16)
	result = run(run_gpu, [batch] * 4, View(32, dot_size=2, opacities=(1, 1, 1, 1)))
	assert np.argwhere(result[:, :, 3]).tolist() == [[15, 15], [15, 16], [16, 15], [16, 16]]
	assert np.all(result[15:17, 15:17, 3] == 255)


def test_colors(run_gpu):
	for color in (0xffffffff, 0xff000000, 0x80102030):
		result = check(run_gpu, [qpsk(200)], View(64, color=color))
		assert result[:, :, 3].max() <= color >> 24


def test_batches_of_any_size(run_gpu):
	check(run_gpu, [qpsk(4096), qpsk(0), qpsk(1), qpsk(65)], View(128))


def test_more_batches_than_are_kept(run_gpu):
	"""The memory is used again, also while the GPU may still draw"""
	batches = [qpsk(200 + 10 * index, seed=index) for index in range(21)]
	for draw_each in (False, True):
		check(run_gpu, batches[:-1], View(128), draw_each)
	check(run_gpu, batches, View(128), True)


def test_clear(run_gpu):
	assert not np.any(run(run_gpu, [], View(50))[:, :, 3])
	assert not np.any(run(run_gpu, [qpsk(100), CLEAR], View(50), True)[:, :, 3])
	check(run_gpu, [qpsk(100), qpsk(200, seed=2), CLEAR, qpsk(50, seed=3), qpsk(60, seed=4)], View(50), True)
