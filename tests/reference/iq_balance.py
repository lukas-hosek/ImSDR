# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""Measures and removes the mirror image that an imbalance between I and Q leaves.

Y(f) = X(f) + c(f) conj(X(-f)), with c(f) = offset + slope u. u is the frequency as a part of half the sample rate."""
import numpy as np

SIZE = 2048
TRANSFORMS_PER_SECOND = 1000
AVERAGING_SECONDS = 5
SHORTEST_AVERAGE = 1000
TRANSFORMS_BEFORE_FIRST_FIT = 300
TRANSFORMS_PER_FIT = 100
LEFT_OUT_HZ = 10_000
HIGHEST_USED = 0.9
EXPECTED_OFFSET = 0.02
EXPECTED_SLOPE = 0.005
HIGHEST_IMBALANCE = 0.1
PIECE_LENGTH = 256
FADE_SECONDS = 0.02
REACH = 6


class Estimator:
	"""Finds the line c(f) from averages over many transforms"""
	def __init__(self, sample_rate):
		self.window = 0.5 - 0.5 * np.cos(2 * np.pi * np.arange(SIZE) / SIZE)
		self.skipped = max(0, int(sample_rate / TRANSFORMS_PER_SECOND) - SIZE)
		self.longest_average = max(SHORTEST_AVERAGE,
			int(AVERAGING_SECONDS * sample_rate / (SIZE + self.skipped)))
		first = int(np.clip(np.ceil(LEFT_OUT_HZ / sample_rate * SIZE), 8, SIZE // 8))
		self.bins = np.arange(first, int(HIGHEST_USED * SIZE / 2) + 1)
		self.samples = np.empty(0, complex)
		self.to_skip = 0
		self.count = 0
		self.until_fit = TRANSFORMS_BEFORE_FIRST_FIT
		self.upper = np.zeros(len(self.bins))
		self.lower = np.zeros(len(self.bins))
		self.product = np.zeros(len(self.bins), complex)
		self.line = np.zeros(2, complex)

	def add(self, samples):
		while len(samples) > 0:
			if self.to_skip > 0:
				count = min(self.to_skip, len(samples))
				self.to_skip -= count
			else:
				count = min(SIZE - len(self.samples), len(samples))
				self.samples = np.concatenate([self.samples, samples[:count]])
				if len(self.samples) == SIZE:
					self.add_transform(self.samples)
					self.samples = np.empty(0, complex)
					self.to_skip = self.skipped
			samples = samples[count:]

	def add_transform(self, samples):
		spectrum = np.fft.fft(samples * self.window)
		upper, lower = spectrum[self.bins], spectrum[SIZE - self.bins]
		self.count = min(self.count + 1, self.longest_average)
		self.upper += (np.abs(upper) ** 2 - self.upper) / self.count
		self.lower += (np.abs(lower) ** 2 - self.lower) / self.count
		self.product += (upper * lower - self.product) / self.count
		self.until_fit -= 1
		if self.until_fit == 0:
			self.until_fit = TRANSFORMS_PER_FIT
			self.fit()

	def fit(self):
		"""Least squares over the pairs of mirrored bins: product = c(-f) upper + c(f) lower"""
		powers = np.sort(np.concatenate([self.upper, self.lower]))
		used = np.maximum(self.upper, self.lower) > 10 * powers[len(powers) // 8]
		if not used.any():
			return
		upper, lower, product = self.upper[used], self.lower[used], self.product[used]
		offset_part = upper + lower
		slope_part = (lower - upper) * self.bins[used] / (SIZE / 2)
		weight = 1 / (upper * lower)
		mixed = (weight * offset_part * slope_part).sum()
		line = np.linalg.solve(
			[[(weight * offset_part ** 2).sum() + 1 / (self.count * EXPECTED_OFFSET ** 2), mixed],
				[mixed, (weight * slope_part ** 2).sum() + 1 / (self.count * EXPECTED_SLOPE ** 2)]],
			[(weight * offset_part * product).sum(), (weight * slope_part * product).sum()])
		if np.abs(line).sum() <= HIGHEST_IMBALANCE:
			self.line = line


def ramp_coefficients():
	"""Of the differences between the samples after and before: together they have nearly the response u"""
	u = np.arange(1, 901) / 1000
	return np.linalg.lstsq(2 * np.sin(np.pi * np.outer(u, np.arange(1, REACH + 1))), u, rcond=None)[0]


def ramp_response(u):
	return 2 * np.sin(np.pi * np.outer(u, np.arange(1, REACH + 1))) @ ramp_coefficients()


def balance(samples, sample_rate, block):
	"""The corrected samples"""
	estimator = Estimator(sample_rate)
	coefficients = ramp_coefficients()
	padded = np.concatenate([np.zeros(REACH), samples, np.zeros(REACH)])
	result = np.empty(len(samples), complex)
	line = np.zeros(2, complex)
	for block_start in range(0, len(samples), block):
		block_end = min(block_start + block, len(samples))
		for start in range(block_start, block_end, PIECE_LENGTH):
			piece = samples[start:min(start + PIECE_LENGTH, block_end)]
			estimator.add(piece)
			line = line + (1 - np.exp(-len(piece) / sample_rate / FADE_SECONDS)) * (estimator.line - line)
			around = padded[start:start + len(piece) + 2 * REACH].copy()
			# The samples after the block aren't known yet
			around[REACH + block_end - start:] = 0
			ramp = np.zeros(len(piece), complex)
			for distance in range(1, REACH + 1):
				after = around[REACH + distance:][:len(piece)]
				before = around[REACH - distance:][:len(piece)]
				ramp += coefficients[distance - 1] * (after - before)
			# The differences are turned by 90 degrees against the filter's result
			result[start:start + len(piece)] = piece - line[0] * np.conj(piece) + 1j * line[1] * np.conj(ramp)
	return result
