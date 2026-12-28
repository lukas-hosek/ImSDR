# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""Learns a pattern that repeats exactly, such as that of the Airspy R2, and subtracts it"""
import numpy as np

PERIOD = 6144 # IQ samples
WINDOW = 8 # periods between two updates
CHECKED_LINES = 12 # at multiples of 1/12 of the rate
CHECKED_AFTER = 8 # windows
HIGHEST_MISFIT = 25


def dither():
	"""From the raw numbers of std::mt19937. Evenly spread ones, such as multiples of the golden ratio, make a line."""
	generator = np.random.MT19937()
	generator._legacy_seeding(5489)
	return (generator.random_raw(2 * PERIOD) / 2 ** 32 - 0.5).reshape(PERIOD, 2)


class PatternSuppressor:
	def __init__(self, rate, time_constant=0.3):
		self.least_weight = WINDOW * PERIOD / rate / time_constant
		self.dither = dither()
		self.table = np.zeros((PERIOD, 2), np.int16)
		self.place = 0 # of the next sample
		self.window_count = 0
		self.restarts = [] # numbers of windows
		self.restart()

	def restart(self):
		"""The table stays until there is a new one"""
		self.pattern = np.zeros((PERIOD, 2))
		self.variances = np.zeros(CHECKED_LINES) # of the lines, from window to window
		self.misfit = CHECKED_LINES # what it is on average while the pattern fits
		self.learned_windows = 0

	def fits(self, change):
		"""Compares by how much the lines are off with what is usual"""
		folded = change.reshape(-1, CHECKED_LINES, 2).mean(0)
		errors = np.abs(np.fft.fft(folded[:, 0] + 1j * folded[:, 1]) / CHECKED_LINES) ** 2
		if self.learned_windows > CHECKED_AFTER:
			self.misfit += ((errors / self.variances).sum() - self.misfit) / 4
			if self.misfit > HIGHEST_MISFIT:
				return False
			errors = np.minimum(errors, 10 * self.variances) # one bad window shouldn't hide the next one
		self.variances += max(1 / self.learned_windows, 0.05) * (np.maximum(errors, 1e-6) - self.variances)
		return True

	def learn(self, mean):
		self.window_count += 1
		change = mean - self.pattern
		if self.learned_windows > 0 and not self.fits(change):
			self.restarts.append(self.window_count)
			self.restart() # not with this window: the gap may be inside it
			return
		self.learned_windows += 1
		self.pattern += max(1 / self.learned_windows, self.least_weight) * change
		self.table = np.clip(np.rint(self.pattern + self.dither), -32768, 32767).astype(np.int16)

	def process(self, samples):
		"""samples: ci16, as rows of I and Q. What doesn't fill a window isn't learned, so only the last call and one
		before skip() may have such a rest"""
		result = []
		for start in range(0, len(samples), WINDOW * PERIOD):
			window = samples[start:start + WINDOW * PERIOD]
			table = np.resize(np.roll(self.table, -self.place, 0), window.shape)
			result.append(np.clip(window.astype(np.int32) - table, -32768, 32767).astype(np.int16))
			if len(window) == WINDOW * PERIOD:
				self.learn(np.roll(window.reshape(WINDOW, PERIOD, 2).mean(0), self.place, 0))
			self.place = (self.place + len(window)) % PERIOD
		return np.concatenate(result)

	def skip(self, count):
		"""Samples that are missing"""
		self.place = (self.place + count) % PERIOD
