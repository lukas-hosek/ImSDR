# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""What a radio does against noise and interference: the noise blanker, the automatic notch, the noise reduction, the
peak filter of CW and the tone squelch"""
import numpy as np

from . import resampler

BLANKER_THRESHOLD = 8
BLANKER_AVERAGE_SECONDS = 0.005
BLANKER_LOWEST_AVERAGE = 1e-7
BLANKER_REACH = 4

SPECTRAL_SIZE = 1024
SPECTRAL_HOP = SPECTRAL_SIZE // 2
NOTCH_THRESHOLD = 31.6
NOTCH_WINDOW_PART_SECONDS = 0.1
NOTCH_WINDOW_PARTS = 4
NOTCH_NEAR, NOTCH_FAR = 4, 6
NOTCH_HALF_WIDTH = 2
NOTCH_POWER_SHARE = 0.5
NOTCH_GAIN_SHARE = 0.3
NOISE_WINDOW_PART_SECONDS = 0.25
NOISE_WINDOW_PARTS = 6
SMOOTHING_SHARE = 0.3
NOISE_BIAS = 3.2
PRIOR_WEIGHT = 0.98
TINY_NOISE = 1e-20
# Over-subtraction and the floor in dB of each strength of the noise reduction
NOISE_REDUCTIONS = {"Off": None, "Low": (1, -12), "High": (2, -20)}

PEAK_CUTOFF = 78

CTCSS_TONES = np.array([67.0, 69.3, 71.9, 74.4, 77.0, 79.7, 82.5, 85.4, 88.5, 91.5, 94.8, 97.4, 100.0, 103.5, 107.2,
	110.9, 114.8, 118.8, 123.0, 127.3, 131.8, 136.5, 141.3, 146.2, 150.0, 151.4, 156.7, 159.8, 162.2, 165.5, 167.9,
	171.3, 173.8, 177.3, 179.9, 183.5, 186.2, 189.9, 192.8, 196.6, 199.5, 203.5, 206.5, 210.7, 218.1, 225.7, 229.1,
	233.6, 241.8, 250.3, 254.1])
TONE_RATE = 1_200
TONE_PASSBAND = 260
TONE_STOPBAND = 600
TONE_CUTOFF = 1.5
LOWEST_TONE = 0.02
TONE_MARGIN = 1.5


def blank_noise(samples, rate, enabled=True):
	"""Late by BLANKER_REACH samples, also when it is off"""
	share = 1 - np.exp(-1 / (BLANKER_AVERAGE_SECONDS * rate))
	average = BLANKER_LOWEST_AVERAGE
	since_over = 2 * BLANKER_REACH + 1
	output = np.empty(len(samples), complex)
	delayed = np.concatenate([np.zeros(BLANKER_REACH), samples])
	for i, sample in enumerate(samples):
		magnitude = abs(sample)
		threshold = BLANKER_THRESHOLD * average
		since_over = 0 if magnitude > threshold else min(since_over + 1, 2 * BLANKER_REACH + 1)
		average = max(average + share * (min(magnitude, threshold) - average), BLANKER_LOWEST_AVERAGE)
		output[i] = 0 if enabled and since_over <= 2 * BLANKER_REACH else delayed[i]
	return output


def peak_filter(samples, rate):
	share = 1 - np.exp(-2 * np.pi * PEAK_CUTOFF / rate)
	first = second = 0j
	output = np.empty(len(samples), complex)
	for i, sample in enumerate(samples):
		first += share * (sample - first)
		second += share * (first - second)
		output[i] = second
	return output


class SlidingMinimum:
	"""Of each value over the last part_count parts of part_updates updates, and the part being filled"""
	def __init__(self, size, part_updates, part_count):
		self.part_updates = max(1, part_updates)
		self.parts = np.full((part_count, size), np.inf)
		self.current = np.full(size, np.inf)
		self.updates = 0
		self.oldest = 0

	def update(self, values):
		self.current = np.minimum(self.current, values)
		minimum = np.minimum(self.current, self.parts.min(axis=0))
		self.updates += 1
		if self.updates == self.part_updates:
			self.parts[self.oldest] = self.current
			self.oldest = (self.oldest + 1) % len(self.parts)
			self.current = np.full(len(values), np.inf)
			self.updates = 0
		return minimum


def pieces_in(seconds, piece_rate):
	return max(1, round(seconds * piece_rate))


def bins_around(values, step):
	"""For each bin: the one step higher and the one step lower"""
	return np.roll(values, -step), np.roll(values, step)


def spectral_filter(samples, rate, notch, reduction="Off", on_from=0, shadows=()):
	"""Late by SPECTRAL_SIZE samples. reduction: one of NOISE_REDUCTIONS. Both are off before the sample on_from.
	The shadows are other signals that get the same gains, such as the parts of the samples; they come after the
	output."""
	size, hop = SPECTRAL_SIZE, SPECTRAL_HOP
	window = np.sqrt(0.5 - 0.5 * np.cos(2 * np.pi * np.arange(size) / size))
	notch_minimum = SlidingMinimum(size, pieces_in(NOTCH_WINDOW_PART_SECONDS, rate / hop), NOTCH_WINDOW_PARTS)
	noise_minimum = SlidingMinimum(size, pieces_in(NOISE_WINDOW_PART_SECONDS, rate / hop), NOISE_WINDOW_PARTS)
	signals = [np.concatenate([np.zeros(hop), signal]) for signal in (samples, *shadows)]
	padded = signals[0]
	outputs = [np.zeros(len(padded) + size, complex) for _ in signals]
	notch_gain = np.ones(size)
	reduction_gain = last_signal_to_noise = None
	for start in range(0, len(padded) - size + 1, hop):
		# Settings change only between pieces. This one ends with the input sample start + size - hop - 1.
		is_on = start + size - hop - 1 >= on_from
		spectrum = np.fft.fft(padded[start:start + size] * window)
		power = np.abs(spectrum) ** 2
		if start == 0:
			notch_power, smoothed = power.copy(), power.copy()

		notch_power += NOTCH_POWER_SHARE * (power - notch_power)
		minima = notch_minimum.update(notch_power)
		near, far = bins_around(minima, NOTCH_NEAR), bins_around(minima, NOTCH_FAR)
		around = (near[0] + near[1] + far[0] + far[1]) / 4
		up, down = bins_around(minima, 1)
		peaks = np.flatnonzero((minima > NOTCH_THRESHOLD * around) & (minima >= up) & (minima >= down))
		target = np.ones(size)
		for offset in range(-NOTCH_HALF_WIDTH, NOTCH_HALF_WIDTH + 1):
			target[(peaks + offset) % size] = 0
		notch_gain += NOTCH_GAIN_SHARE * (target - notch_gain)

		smoothed += SMOOTHING_SHARE * (power - smoothed)
		noise = noise_minimum.update(smoothed)
		strength = NOISE_REDUCTIONS[reduction] if is_on else None
		gain = np.ones(size)
		if strength is None:
			reduction_gain = None
		else:
			over_subtraction, floor_db = strength
			signal_to_noise = power / np.maximum(over_subtraction * NOISE_BIAS * noise, TINY_NOISE)
			if reduction_gain is None:
				reduction_gain, last_signal_to_noise = np.ones(size), signal_to_noise
			prior = (PRIOR_WEIGHT * reduction_gain ** 2 * last_signal_to_noise
				+ (1 - PRIOR_WEIGHT) * np.maximum(signal_to_noise - 1, 0))
			reduction_gain = np.maximum(prior / (1 + prior), 10 ** (floor_db / 20))
			last_signal_to_noise = signal_to_noise
			gain = reduction_gain
		if notch and is_on:
			gain = gain * notch_gain
		for signal, output in zip(signals, outputs):
			piece = np.fft.fft(signal[start:start + size] * window)
			output[start:start + size] += np.fft.ifft(piece * gain) * window
	results = [np.concatenate([np.zeros(hop), output])[:len(samples)] for output in outputs]
	return results[0] if not shadows else results


def tone_squelch(demodulated, rate, tone):
	"""Whether it is open after each sample at TONE_RATE. tone: an index in CTCSS_TONES, or None."""
	slow = resampler.resample(demodulated.astype(complex), rate, TONE_RATE, TONE_PASSBAND, stopband=TONE_STOPBAND)
	share = 1 - np.exp(-2 * np.pi * TONE_CUTOFF / TONE_RATE)
	phases = np.zeros(len(CTCSS_TONES))
	first = np.zeros(len(CTCSS_TONES), complex)
	second = np.zeros(len(CTCSS_TONES), complex)
	is_open = np.empty(len(slow), bool)
	for i, sample in enumerate(slow):
		phases += CTCSS_TONES / TONE_RATE
		phases -= np.round(phases)
		first += share * (sample * np.exp(-2j * np.pi * phases) - first)
		second += share * (first - second)
		amplitudes = 2 * np.abs(second)
		strongest = np.argmax(amplitudes)
		runner_up = np.max(np.delete(amplitudes, strongest))
		is_open[i] = tone is None or (strongest == tone and amplitudes[strongest] > LOWEST_TONE
			and amplitudes[strongest] > TONE_MARGIN * runner_up)
	return is_open
