# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""Changes the sample rate by any ratio"""
import numpy as np

DESIGN_STOPBAND_DB = 86
FILTER_COUNT = 128
VECTOR = 8


def kaiser_length(stopband_db, transition):
	return int(np.ceil((stopband_db - 7.95) / (2.285 * 2 * np.pi * transition))) + 1


def filters(input_rate, output_rate, passband, stopband=None):
	"""One row per position between two input samples"""
	if stopband is None:
		stopband = min(input_rate, output_rate) - passband
	length = kaiser_length(DESIGN_STOPBAND_DB, (stopband - passband) / input_rate)
	length = -(-length // VECTOR) * VECTOR
	distance = np.arange(length) - (length / 2 - 1) - np.arange(FILTER_COUNT + 1)[:, None] / FILTER_COUNT
	beta = 0.1102 * (DESIGN_STOPBAND_DB - 8.7)
	window = np.i0(beta * np.sqrt(1 - (distance / (length / 2)) ** 2)) / np.i0(beta)
	result = np.sinc((passband + stopband) / input_rate * distance) * window
	return result / result.sum(axis=1, keepdims=True)


def resample(samples, input_rate, output_rate, passband, correction=1, stopband=None):
	table = filters(input_rate, output_rate, passband, stopband)
	length = table.shape[1]
	padded = np.concatenate([np.zeros(length - 1), samples])
	step = input_rate / output_rate / correction
	position = np.arange(int(np.ceil(len(samples) / step))) * step
	first = np.floor(position).astype(int)
	filter_position = (position - first) * FILTER_COUNT
	index = np.floor(filter_position).astype(int)
	weight = (filter_position - index)[:, None]
	coefficients = table[index] * (1 - weight) + table[index + 1] * weight
	return (padded[first[:, None] + np.arange(length)] * coefficients).sum(axis=1)
