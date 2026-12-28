# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""Learns a pattern that repeats exactly, such as that of the Airspy R2, and subtracts it"""
import numpy as np

PERIOD = 6144 # IQ samples
WINDOW = 8 # periods between two updates
TIME_CONSTANT = 0.3 # s, of the average where nothing but noise disturbs it
LONGEST_MEMORY = 30 # times that
QUIET = 0.0023 # the variance of a line in a window, from the noise of the Airspy without gain, and the lowest that is
# believed
SMOOTHING = 0.3 # of the variances
LEAST_CLEARNESS = 10 # the power of a line over its variance
STRONG_LINES = np.arange(0, PERIOD, 512)
HIGHEST_STRONG_POWER = 52 ** 2 # -50 dBFS
HIGHEST_POWER = 6.5 ** 2 # -68 dBFS, of the other lines
CLEARNESS_FOR_CHECK = 30
HIGHEST_VOTE = 3
LEAST_ADVANTAGE = 2 # per window
HIGHEST_EVIDENCE = 10 # against the pattern
HIGHEST_DOUBT = 20 # about a line
STRONGEST_VOTE_AGAINST = -12 # a line, so that it takes two windows to give it up
MOST_MISSING_STRONG_LINES = 2 # more mean a loss of samples
MOST_MISSING_LINES = 5
LEAK = 0.1 # of these counts, per window
LEAK_PER_LINE = 1 / 2000 # that is known, of the second count. Chance adds a little less.
DECAY = 0.98 # per window, of the number of missing lines that is allowed, after it was doubled

# Each half of the window is weighted with a triangle, so that a strong carrier leaks less onto the lines beside it. The
# weights at each place of the pattern have an average of 1, so the pattern itself stays the same.
RISE = np.arange(PERIOD) / PERIOD
WEIGHTS = np.stack([RISE, 1 + RISE, 2 - RISE, 1 - RISE] * 2)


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
		self.highest_powers = np.full(PERIOD, HIGHEST_POWER)
		self.highest_powers[STRONG_LINES] = HIGHEST_STRONG_POWER
		self.highest_powers[PERIOD // 2] = np.inf
		self.most_missing = MOST_MISSING_LINES
		self.place = 0 # of the next sample
		self.window_count = 0
		self.restarts = [] # numbers of windows
		self.restart()

	def restart(self):
		self.lines = np.zeros(PERIOD, complex) # of the pattern
		self.variances = np.zeros(PERIOD) # of them
		self.smoothed = np.zeros(PERIOD) # variances in the windows
		self.uncertainties = np.full(PERIOD, 1e30)
		self.doubts = np.zeros(PERIOD)
		self.evidence = 0
		self.missing_count = 0 # known lines that weren't in the windows, recently
		self.missing_strong_count = 0

	def check(self, lines, disturbances):
		"""Whether the pattern is still in the window. A line that isn't is no longer trusted: it was a signal."""
		power = np.abs(self.lines) ** 2
		rests = np.abs(lines - self.lines) ** 2
		# A line at another place leaves up to four times its power. What is far above that is a signal.
		votes = (np.abs(lines) ** 2 - rests) / np.maximum(disturbances, rests - 5 * power) # for the line
		is_used = power < self.highest_powers
		is_well_known = is_used & (power > CLEARNESS_FOR_CHECK * self.variances)
		sum_of_votes = np.clip(votes[is_well_known], -HIGHEST_VOTE, HIGHEST_VOTE).sum()
		self.evidence = max(self.evidence - sum_of_votes - LEAST_ADVANTAGE, 0)

		is_known = power > LEAST_CLEARNESS * self.variances
		is_missing = is_used & (self.doubts - np.where(is_known, votes, 0) > HIGHEST_DOUBT)
		self.doubts = np.maximum(self.doubts - np.where(is_known, np.maximum(votes, STRONGEST_VOTE_AGAINST), 0), 0)
		is_doubted = self.doubts > HIGHEST_DOUBT
		self.variances = np.where(is_doubted, power, self.variances)
		self.doubts[is_doubted] = 0

		if self.evidence > HIGHEST_EVIDENCE:
			return False
		self.missing_strong_count = max(self.missing_strong_count - LEAK, 0) + is_missing[STRONG_LINES].sum()
		if self.missing_strong_count > MOST_MISSING_STRONG_LINES:
			return False
		self.most_missing = max(DECAY * self.most_missing, MOST_MISSING_LINES)
		leak = LEAK + LEAK_PER_LINE * is_known.sum()
		self.missing_count = max(self.missing_count - leak, 0) + is_missing.sum()
		if self.missing_count <= self.most_missing:
			return True
		self.most_missing *= 2 # carriers beside the lines may be the reason, and would be again
		return False

	def measure_disturbances(self, differences):
		"""The variance of each line in the window, because of noise and signals: from half of the window, and also its
		neighbours"""
		means = sum(np.roll(differences, shift) for shift in range(-2, 3)) / 5
		# A narrow signal is on fewer lines than that
		self.smoothed += SMOOTHING * (np.maximum(differences, means) - self.smoothed)
		return np.maximum(np.maximum(means, self.smoothed), QUIET)

	def learn(self, periods):
		self.window_count += 1
		periods = periods * np.roll(WEIGHTS, self.place, 1)[..., np.newaxis]
		lines = find_lines(periods)
		differences = np.abs(lines - find_lines(periods[:WINDOW // 2])) ** 2
		disturbances = self.measure_disturbances(differences)
		if not self.check(lines, disturbances):
			self.restarts.append(self.window_count)
			self.restart()
			disturbances = self.measure_disturbances(differences) # the loss itself looks like one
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
		is_pattern &= power < self.highest_powers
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
