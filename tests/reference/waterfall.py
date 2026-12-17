# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""The waterfall with numpy, as a reference for gpu::Waterfall"""
from dataclasses import dataclass

import numpy as np

# What test_waterfall.py tells the GPU to use where there is no signal
BACKGROUND = -1


@dataclass
class Line:
	"""One line of the spectrum: the power of each bin, from the lowest frequency to the highest"""
	power: np.ndarray
	centre: float
	rate: float


@dataclass
class View:
	width: int
	height: int
	lowest: float  # Hz, the left edge
	highest: float  # Hz, the right edge
	min_db: float = -120
	max_db: float = -20


def rows(lines, lines_per_row=1):
	"""Merges the lines into rows, the newest first. A line with another range always starts a new row."""
	result = []
	count = 0
	for line in lines:
		last = result[0] if result else None
		if last and count < lines_per_row and (last.centre, last.rate, len(last.power)) == (
				line.centre, line.rate, len(line.power)):
			result[0] = Line(np.maximum(last.power, line.power), line.centre, line.rate)
			count += 1
		else:
			result.insert(0, line)
			count = 1
	return result


def draw(lines, view, lines_per_row=1):
	"""For each pixel the number of its colour, 0 to 255, or BACKGROUND"""
	pixels = np.full((view.height, view.width), BACKGROUND)
	edges = view.lowest + np.arange(view.width + 1) * (view.highest - view.lowest) / view.width
	for y, row in enumerate(rows(lines, lines_per_row)[:view.height]):
		size = len(row.power)
		bins = np.floor((edges - row.centre) / (row.rate / size) + size / 2 + 0.5).astype(int)
		for x, (first, end) in enumerate(zip(bins[:-1], bins[1:])):
			if 0 <= first < size:
				power = row.power[first:max(end, first + 1)].max()
				level = 10 * np.log10(max(power, 1e-30))
				position = (level - view.min_db) / (view.max_db - view.min_db)
				pixels[y, x] = np.clip(np.round(position * 255), 0, 255)
	return pixels
