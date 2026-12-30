# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""The constellation with numpy, as a reference for gpu::Constellation"""
from dataclasses import dataclass

import numpy as np

BATCHES = 4


@dataclass
class View:
	size: int  # pixels of the square
	reach: float = 16384  # the value at its edges
	dot_size: float = 1.6
	opacities: tuple = (0.95, 0.6, 0.35, 0.2)  # the latest first
	color: int = 0xff_30_a0_f0  # alpha, blue, green, red


def coverage(positions, view):
	"""How much of each column of pixels each dot covers, from 0 to 1"""
	begin = positions[:, None] - view.dot_size / 2
	pixels = np.arange(view.size)
	return np.clip(np.minimum(begin + view.dot_size, pixels + 1) - np.maximum(begin, pixels), 0, None)


def opacity(batches, view):
	"""Of each pixel, from 0 to 1. batches: the symbols, real and imaginary parts in two columns, the latest last"""
	through = np.ones((view.size, view.size))
	for batch, dot_opacity in zip(batches[::-1], view.opacities):
		scale = view.size / (2 * view.reach)
		x = coverage(view.size / 2 + batch[:, 0] * scale, view)
		y = coverage(view.size / 2 - batch[:, 1] * scale, view)
		for dot_x, dot_y in zip(x, y):
			through *= 1 - np.minimum(np.outer(dot_y, dot_x) * dot_opacity, 0.9995)
	return 1 - through


def draw(batches, view):
	"""The pixels as red, green, blue and alpha"""
	pixels = np.empty((view.size, view.size, 4), int)
	pixels[:] = [view.color >> shift & 0xff for shift in (0, 8, 16, 24)]
	pixels[:, :, 3] = np.round(opacity(batches, view) * (view.color >> 24))
	return pixels
