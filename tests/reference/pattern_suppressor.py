# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""Learns a pattern that repeats exactly, such as that of the Airspy R2, and subtracts it"""
import numpy as np

PERIOD = 6144 # IQ samples
WINDOW = 8 # periods between two updates
CHECKED_LINES = 12 # at multiples of 1/12 of the rate
HIGHEST_LINE_MISFIT = 10
HIGHEST_MISFIT = 14


def dither():
	"""From the raw numbers of std::mt19937. Evenly spread ones, such as multiples of the golden ratio, make a line."""
	generator = np.random.MT19937()
	generator._legacy_seeding(5489)
	return (generator.random_raw(2 * PERIOD) / 2 ** 32 - 0.5).reshape(PERIOD, 2)


def checked_lines(periods):
	"""periods: I and Q in the last axis, and the samples of a period in the one before it"""
	folded = periods.reshape(*periods.shape[:-2], -1, CHECKED_LINES, 2).mean(-3)
	return np.fft.fft(folded[..., 0] + 1j * folded[..., 1]) / CHECKED_LINES


class PatternSuppressor:
	def __init__(self, rate, time_constant=0.3):
		self.least_weight = WINDOW * PERIOD / rate / time_constant
		self.dither = dither()
		self.table = np.zeros((PERIOD, 2), np.int16)
		self.place = 0 # of the next sample
		self.window_count = 0
		self.restarts = [] # numbers of windows
		self.last_window = None
		self.restart()

	def restart(self):
		self.pattern = np.zeros((PERIOD, 2))
		self.misfit = 0
		self.learned_windows = 0

	def fits(self, lines, variances):
		"""Whether the window is as far from the last one as from the pattern"""
		last_lines, last_variances = self.last_window
		from_pattern = np.abs(lines - checked_lines(self.pattern)) ** 2 / variances
		from_last = np.abs(lines - last_lines) ** 2 / (variances + last_variances)
		misfit = np.minimum(from_pattern, HIGHEST_LINE_MISFIT) - np.minimum(from_last, HIGHEST_LINE_MISFIT)
		self.misfit += (misfit.sum() - self.misfit) / 4
		return self.misfit <= HIGHEST_MISFIT

	def learn(self, periods):
		self.window_count += 1
		of_periods = checked_lines(periods)
		lines = of_periods.mean(0)
		variances = np.maximum((np.abs(of_periods - lines) ** 2).sum(0) / (WINDOW * (WINDOW - 1)), 1e-6)
		if self.learned_windows > 0 and not self.fits(lines, variances):
			self.restarts.append(self.window_count)
			self.restart()
		self.last_window = lines, variances
		self.learned_windows += 1
		self.pattern += max(1 / self.learned_windows, self.least_weight) * (periods.mean(0) - self.pattern)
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
				self.learn(np.roll(window.reshape(WINDOW, PERIOD, 2), self.place, 1))
			self.place = (self.place + len(window)) % PERIOD
		return np.concatenate(result)

	def skip(self, count):
		"""Samples that are missing"""
		self.place = (self.place + count) % PERIOD
