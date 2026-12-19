# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""Measures and removes the mirror image that an imbalance between I and Q leaves.

Y(f) = X(f) + c(f) conj(X(-f)), with c(f) = offset + slope u. u is the frequency as a part of half the sample rate."""
import numpy as np

SIZE = 2048
TRANSFORMS_PER_SECOND = 1000
AVERAGING_SECONDS = 5
SHORTEST_AVERAGE = 1000
GROUPS = 16
TRANSFORMS_PER_TURN = 25
LEFT_OUT_HZ = 10_000
HIGHEST_USED = 0.9
HIGHEST_IMBALANCE = 0.1
CAUTION = 8
PIECE_LENGTH = 256
FADE_SECONDS = 0.02
REACH = 6


class Estimator:
	"""Finds the line c(f) from averages over many transforms. They are kept in groups that take turns, so that the
	differences between these tell how certain the line is."""
	def __init__(self, sample_rate):
		self.window = 0.5 - 0.5 * np.cos(2 * np.pi * np.arange(SIZE) / SIZE)
		self.skipped = max(0, int(sample_rate / TRANSFORMS_PER_SECOND) - SIZE)
		self.longest_average = max(SHORTEST_AVERAGE,
			int(AVERAGING_SECONDS * sample_rate / (SIZE + self.skipped))) // GROUPS
		first = int(np.clip(np.ceil(LEFT_OUT_HZ / sample_rate * SIZE), 8, SIZE // 8))
		self.bins = np.arange(first, int(HIGHEST_USED * SIZE / 2) + 1)
		self.samples = np.empty(0, complex)
		self.to_skip = 0
		self.transforms = 0
		self.lengths = np.zeros(GROUPS, int)
		self.upper = np.zeros((GROUPS, len(self.bins)))
		self.lower = np.zeros((GROUPS, len(self.bins)))
		self.product = np.zeros((GROUPS, len(self.bins)), complex)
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
		group = self.transforms // TRANSFORMS_PER_TURN % GROUPS
		self.lengths[group] = min(self.lengths[group] + 1, self.longest_average)
		self.upper[group] += (np.abs(upper) ** 2 - self.upper[group]) / self.lengths[group]
		self.lower[group] += (np.abs(lower) ** 2 - self.lower[group]) / self.lengths[group]
		self.product[group] += (upper * lower - self.product[group]) / self.lengths[group]
		self.transforms += 1
		if self.transforms % (GROUPS * TRANSFORMS_PER_TURN) == 0:
			self.fit()

	def fit(self):
		"""Least squares over the pairs of mirrored bins: product = c(-f) upper + c(f) lower"""
		upper, lower = self.upper.mean(0), self.lower.mean(0)
		powers = np.sort(np.concatenate([upper, lower]))
		used = (np.maximum(upper, lower) > 10 * powers[len(powers) // 8]) & (
			np.abs(self.product.mean(0)) <= HIGHEST_IMBALANCE * (upper + lower))
		if not used.any():
			return
		upper, lower, product = upper[used], lower[used], self.product[:, used]
		offset_part = upper + lower
		slope_part = (lower - upper) * self.bins[used] / (SIZE / 2)
		weight = 1 / (upper * lower)
		# Without the part that the imbalance itself explains, the slope's error is independent of the other one
		place = (weight * offset_part * slope_part).sum() / (weight * offset_part ** 2).sum()
		slope_part = slope_part - place * offset_part
		imbalance, slope = (trusted_mean((weight * part * product).sum(1) / (weight * part ** 2).sum())
			for part in (offset_part, slope_part))
		line = np.array([imbalance - place * slope, slope])
		if np.abs(line).sum() <= HIGHEST_IMBALANCE:
			self.line = line


def trusted_mean(results):
	"""Smaller than the mean, the more the groups differ"""
	mean = results.mean()
	variance = (np.abs(results - mean) ** 2).sum() / (GROUPS * (GROUPS - 1))
	return mean * max(0, 1 - CAUTION * variance / np.abs(mean) ** 2)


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
