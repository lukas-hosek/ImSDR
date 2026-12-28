# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""Learns a pattern that repeats exactly, such as that of the Airspy R2, and subtracts it"""
import numpy as np

PERIOD = 6144 # IQ samples
WINDOW = 8 # periods between two updates
TIME_CONSTANT = 0.3 # s, of the average where nothing but noise disturbs it
LONGEST_MEMORY = 30 # times that
QUIET = 0.0017 # the variance of a line in a window, from the noise of the Airspy without gain
SMALLEST_VARIANCE = 1e-6
LEAST_CLEARNESS = 10 # the power of a line over its variance
HIGHEST_POWER = 52 ** 2 # -50 dBFS
CLEARNESS_FOR_CHECK = 30
HIGHEST_VOTE = 3
LEAST_ADVANTAGE = 2 # per window
HIGHEST_EVIDENCE = 10 # against the pattern
HIGHEST_DOUBT = 20 # about a line
MOST_DISTRUSTED_LINES = 5
DISTRUST_BY_CHANCE = 1 / 2000 # more than the share of the lines that it befalls in a window


def dither():
	"""From the raw numbers of std::mt19937. Evenly spread ones, such as multiples of the golden ratio, make a line."""
	generator = np.random.MT19937()
	generator._legacy_seeding(5489)
	return (generator.random_raw(2 * PERIOD) / 2 ** 32 - 0.5).reshape(PERIOD, 2)


def find_lines(periods):
	mean = periods.mean(0)
	return np.fft.fft(mean[:, 0] + 1j * mean[:, 1]) / PERIOD


class PatternSuppressor:
	def __init__(self, rate):
		self.forgetting = WINDOW * PERIOD / rate / TIME_CONSTANT
		self.dither = dither()
		self.table = np.zeros((PERIOD, 2), np.int16)
		self.place = 0 # of the next sample
		self.window_count = 0
		self.restarts = [] # numbers of windows
		self.restart()

	def restart(self):
		self.lines = np.zeros(PERIOD, complex) # of the pattern
		self.variances = np.zeros(PERIOD) # of them
		self.uncertainties = np.full(PERIOD, 1e30)
		self.doubts = np.zeros(PERIOD)
		self.evidence = 0
		self.distrusted_count = 0 # recently

	def check(self, lines, disturbances):
		"""Whether the pattern is still in the window. A line that isn't is no longer trusted: it was a signal."""
		power = np.abs(self.lines) ** 2
		votes = (np.abs(lines) ** 2 - np.abs(lines - self.lines) ** 2) / disturbances # for the line
		is_well_known = power > CLEARNESS_FOR_CHECK * self.variances
		sum_of_votes = np.clip(votes[is_well_known], -HIGHEST_VOTE, HIGHEST_VOTE).sum()
		self.evidence = max(self.evidence - sum_of_votes - LEAST_ADVANTAGE, 0)

		is_known = power > LEAST_CLEARNESS * self.variances
		self.doubts = np.maximum(self.doubts - np.where(is_known, votes, 0), 0)
		is_doubted = self.doubts > HIGHEST_DOUBT
		self.variances = np.where(is_doubted, power, self.variances)
		uncertainties = np.maximum(self.uncertainties, self.forgetting * disturbances)
		self.uncertainties = np.where(is_doubted, uncertainties, self.uncertainties)
		self.doubts[is_doubted] = 0
		self.distrusted_count = max(self.distrusted_count - DISTRUST_BY_CHANCE * is_known.sum(), 0) + is_doubted.sum()
		return self.evidence <= HIGHEST_EVIDENCE and self.distrusted_count <= MOST_DISTRUSTED_LINES

	def learn(self, periods):
		self.window_count += 1
		lines = find_lines(periods)
		# The variance of each line, because of noise and signals: from half of the window, and also its neighbours
		disturbances = np.abs(lines - find_lines(periods[:WINDOW // 2])) ** 2
		disturbances = sum(np.roll(disturbances, shift) for shift in range(-2, 3)) / 5
		disturbances = np.maximum(disturbances, SMALLEST_VARIANCE)
		if not self.check(lines, disturbances):
			self.restarts.append(self.window_count)
			self.restart()
		# The more a line is disturbed, the less the window counts for it, and the longer it is remembered
		forgetting = self.forgetting * np.clip(np.sqrt(QUIET / disturbances), 1 / LONGEST_MEMORY, 1)
		share = self.uncertainties / ((1 - forgetting) * disturbances + self.uncertainties)
		self.uncertainties = share * disturbances
		change = lines - self.lines
		self.lines = self.lines + share * change
		# Signals that change only from window to window show in the change. So does an error of the old value, as
		# far as it still counts.
		disturbances = np.maximum(disturbances, (1 - share) * np.abs(change) ** 2)
		self.variances = (1 - share) ** 2 * self.variances + share ** 2 * disturbances
		power = np.abs(self.lines) ** 2
		is_pattern = power > LEAST_CLEARNESS * self.variances
		is_pattern &= (power < HIGHEST_POWER) | (np.arange(PERIOD) == PERIOD // 2)
		pattern = np.fft.ifft(np.where(is_pattern, self.lines, 0)) * PERIOD
		pattern = np.stack([pattern.real, pattern.imag], 1)
		self.table = np.clip(np.rint(pattern + self.dither), -32768, 32767).astype(np.int16)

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
