# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""Learns the pattern that repeats every 12288 real samples of the ADC, so every 6144 of IQ, and subtracts it"""
import sys
from pathlib import Path

import numpy as np
from scipy.signal import oaconvolve

sys.path.insert(0, str(Path(__file__).parents[2]))
from reference.front_end import halfband

PERIOD = 6144 # IQ samples
WINDOW = 8 # periods between two updates
SHORT = 12 # the lines at whole MHz repeat after so many


def to_iq(real):
	"""As dsp::RealToIqConverter12Bit does it: ci16, in which a step of the ADC has 8 units"""
	shifted = real.astype(np.complex64) * np.tile(np.array([1, 1j, -1, -1j], np.complex64), len(real) // 4)
	result = oaconvolve(shifted, halfband(0.95 / 4).astype(np.float32))[:len(real):2] * 16
	return np.rint(result.astype(np.complex64).view(np.float32)).astype(np.int16).reshape(-1, 2)


class Suppressor:
	"""It begins afresh when the pattern doesn't fit any more, as after lost samples"""
	def __init__(self, rate, time_constant=0.3, limit=25):
		self.weight = WINDOW * PERIOD / rate / time_constant
		self.limit = limit
		# The raw numbers of std::mt19937. Evenly spread ones, such as multiples of the golden ratio, make a line.
		generator = np.random.MT19937()
		generator._legacy_seeding(5489)
		self.dither = (generator.random_raw(2 * PERIOD) / 2 ** 32 - 0.5).reshape(PERIOD, 2)
		self.table = np.zeros((PERIOD, 2), np.int16)
		self.windows = 0
		self.restarts = [] # numbers of windows
		self.restart()

	def restart(self):
		"""The table stays until there is a new one"""
		self.pattern = np.zeros((PERIOD, 2))
		self.variance = np.zeros(SHORT)
		self.misfit = SHORT # what it is on average while the pattern fits
		self.count = 0

	def lines(self, pattern):
		"""The lines at whole MHz, which are the strongest"""
		values = pattern.reshape(-1, SHORT, 2).mean(0)
		return np.fft.fft(values[:, 0] + 1j * values[:, 1]) / SHORT

	def fits(self, mean):
		"""Compares the errors of the lines with those that they had so far"""
		error = np.abs(self.lines(mean) - self.lines(self.pattern)) ** 2
		if self.count > 8:
			self.misfit += ((error / self.variance).sum() - self.misfit) / 4
			if self.misfit > self.limit:
				return False
			error = np.minimum(error, 10 * self.variance) # one bad window shouldn't hide the next one
		self.variance += max(1 / self.count, 0.05) * (np.maximum(error, 1e-6) - self.variance)
		return True

	def process_window(self, samples):
		result = samples - np.tile(self.table, (WINDOW, 1))
		mean = samples.reshape(WINDOW, PERIOD, 2).mean(0)
		self.windows += 1
		if self.count > 0 and not self.fits(mean):
			self.restarts.append(self.windows)
			self.restart() # not with this window: the gap may be inside it
			return result
		self.count += 1
		self.pattern += max(1 / self.count, self.weight) * (mean - self.pattern)
		self.table = np.rint(self.pattern + self.dither).astype(np.int16)
		return result

	def process(self, samples):
		size = WINDOW * PERIOD
		count = len(samples) // size
		return np.concatenate([self.process_window(samples[i * size:(i + 1) * size]) for i in range(count)])


def spectrum(samples, size=98304):
	"""dBFS of the ADC, as the average power in each bin; a line reads its own level. Whole MHz lie on bins."""
	window = np.blackman(size).astype(np.float32)
	pieces = samples[:len(samples) // size * size].astype(np.float32).reshape(-1).view(np.complex64).reshape(-1, size)
	power = (np.abs(np.fft.fft(pieces * window / window.sum(), axis=1)) ** 2).mean(0)
	return 10 * np.log10(np.fft.fftshift(power) / 16384 ** 2 + 1e-30)
