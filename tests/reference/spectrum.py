# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""The lines of a spectrum, as the GPU calculates them"""
import numpy as np

# The factors of the cosines that add up to each window. The names are in the order of dsp::WindowFunction.
WINDOWS = {
	"hann": [0.5, 0.5],
	"blackman_harris": [0.35875, 0.48829, 0.14128, 0.01168],
	"flat_top": [0.21557895, 0.41663158, 0.277263158, 0.083578947, 0.006947368],
}


def window(name, size):
	angle = 2 * np.pi * np.arange(size) / size
	return sum((-1) ** term * factor * np.cos(term * angle) for term, factor in enumerate(WINDOWS[name]))


def lines_of_short_stretches(samples, stretch, size, window_name, sample_rate, line_rate):
	"""The same as lines(), but the SDR is retuned after every stretch of samples, which is too short for a transform"""
	interval = round(sample_rate / line_rate)
	weights = window(window_name, stretch)
	newest = {}
	# The last stretch isn't over yet
	for start in range(0, len(samples) - stretch, stretch):
		spectrum = np.fft.fft(samples[start:start + stretch] * weights, size) / weights.sum()
		# It counts for the line in which the next stretch begins, unless that has a newer one
		newest[(start + stretch) // interval] = np.fft.fftshift(np.abs(spectrum) ** 2)
	complete = len(samples) // interval
	return np.array([power for line, power in sorted(newest.items()) if line < complete])


def lines(samples, size, window_name, sample_rate, line_rate):
	"""One row per line, from the lowest frequency to the highest"""
	interval = round(sample_rate / line_rate)
	hop = min(size // 4, interval)
	weights = window(window_name, size)
	powers = {}
	for start in range(0, len(samples) - size + 1, hop):
		spectrum = np.fft.fft(samples[start:start + size] * weights) / weights.sum()
		# A transform counts for the line in which its last sample arrives
		line = (start + size - 1) // interval
		powers.setdefault(line, []).append(np.fft.fftshift(np.abs(spectrum) ** 2))
	complete = len(samples) // interval
	return np.array([np.mean(power, axis=0) for line, power in sorted(powers.items()) if line < complete])
