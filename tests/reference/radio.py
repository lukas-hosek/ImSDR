# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""What a radio does with the DSP stream"""
import numpy as np

from . import front_end, resampler

BAND_STOPBAND_DB = 82
USABLE_SHARE = 0.45
DE_EMPHASIS_MATCHED = 15_000


def shift(samples, rate, hz, start=0):
	return samples * np.exp(2j * np.pi * ((np.arange(len(samples)) + start) * hz / rate % 1))


def down_convert(samples, input_rate, output_rate, passband, center):
	samples = shift(samples, input_rate, -center)
	factor = 1
	while input_rate / (2 * factor) * USABLE_SHARE >= passband:
		factor *= 2
	rate = input_rate / factor
	passband = min(passband, USABLE_SHARE * min(rate, output_rate))
	return resampler.resample(front_end.decimate(samples, factor), rate, output_rate, passband)


def band_filter(rate, transition, low, high):
	"""The coefficients"""
	length = resampler.kaiser_length(BAND_STOPBAND_DB, transition / rate) | 1
	distance = np.arange(length) - length // 2
	# Without the zeros at both ends
	window = np.kaiser(length + 2, 0.1102 * (BAND_STOPBAND_DB - 8.7))[1:-1]
	lowpass = np.sinc((high - low) / rate * distance) * window
	return lowpass / lowpass.sum() * np.exp(1j * np.pi * (high + low) / rate * distance)


def filter_band(samples, rate, transition, low, high):
	return np.convolve(samples, band_filter(rate, transition, low, high))[:len(samples)]


def demodulate_fm(samples, rate, deviation):
	previous = np.concatenate([[0], samples[:-1]])
	return np.angle(samples * previous.conj()) * rate / (2 * np.pi * deviation)


def de_emphasis_gain(frequency, time_constant):
	"""That of the analog network"""
	return 1 / np.sqrt(1 + (2 * np.pi * frequency * time_constant) ** 2)


def de_emphasis(audio, rate, time_constant):
	"""The decay is that of the analog network, and the gain is the same at 0 Hz and at one other frequency"""
	if time_constant == 0:
		return audio
	decay = np.exp(-1 / (time_constant * rate))
	turn = np.exp(-2j * np.pi * DE_EMPHASIS_MATCHED / rate)
	wanted = de_emphasis_gain(DE_EMPHASIS_MATCHED, time_constant)

	def gain(zero, z):
		return abs((1 - decay) / (1 + zero) * (1 + zero * z) / (1 - decay * z))

	# Between no zero, which lets too much through, and one that suppresses half the sample rate
	low, high = 0.0, 1.0
	for _ in range(60):
		middle = (low + high) / 2
		low, high = (middle, high) if gain(middle, turn) > wanted else (low, middle)
	result = np.empty(len(audio), complex)
	last_input = last_output = 0
	for i, sample in enumerate(audio):
		last_output = (1 - decay) / (1 + low) * (sample + low * last_input) + decay * last_output
		last_input = sample
		result[i] = last_output
	return result


def receive_wfm(samples, rate, offset, filter_width=200_000, time_constant=50e-6):
	"""A whole radio, with the mono audio of an FM station"""
	channel_rate = 384_000
	channel = down_convert(samples, rate, channel_rate, 140_000, offset)
	channel = filter_band(channel, channel_rate, 30_000, -filter_width / 2, filter_width / 2)
	levels = demodulate_fm(channel, channel_rate, 75_000)
	audio = resampler.resample(levels, channel_rate, 48_000, 15_000, stopband=19_000)
	return de_emphasis(audio, 48_000, time_constant).real
