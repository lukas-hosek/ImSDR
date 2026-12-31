# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""Compares ways to draw 490 rows of the waterfall with 1084 pixels each, all zoomed out"""
import numpy as np

import lab

WIDTH, ROWS = 1084, 490


class Picture(lab.Line):
	def __init__(self, size, read, first=0.5):
		super().__init__(1024)
		self.bins = size
		self.first = first
		self.levels = np.random.default_rng(1).integers(0, 65536, (ROWS, size), dtype=np.uint16)
		self.buffer("levels", self.levels)
		self.buffer("reduced", self.levels.reshape(ROWS, -1, 16).max(axis=2))
		self.commands[2] = f"buffer sum {WIDTH * ROWS * 4}"
		self.size = WIDTH * ROWS
		step = size / WIDTH
		self.run_pass(lab.HERE / "shaders" / "Rows.comp", ((WIDTH + 63) // 64, ROWS),
			["@levels", "@reduced", "@sum", WIDTH, size, float(first), step], READ=read)

	def error(self, power):
		"""The number of wrong pixels"""
		pixels = power.view(np.uint32).reshape(ROWS, WIDTH)
		places = np.arange(WIDTH + 1, dtype=np.float32) * np.float32(self.bins / WIDTH)
		edges = np.floor(np.float32(self.first) + places).astype(int)
		wrong = 0
		for x in range(WIDTH):
			if edges[x] < self.bins:
				end = min(max(edges[x + 1], edges[x] + 1), self.bins)
				wrong += np.count_nonzero(pixels[:, x] != self.levels[:, edges[x]:end].max(axis=1))
		return wrong


if __name__ == "__main__":
	for size in (4096, 16384, 65536, 262144):
		ways = ("bin by bin, as the app did", "word by word", "four words at a time", "with a row of 16 times fewer")
		lab.compare({f"{size}, {name}": Picture(size, read) for read, name in enumerate(ways)}, rounds=3)
