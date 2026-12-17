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


AUDIO_RATE = 48_000
NARROW_PASSBAND = 20_000
NFM_DEVIATION = 5_000
NFM_DE_EMPHASIS = 750e-6
AGC_TARGET = 0.5
AGC_PIECE = 48
AGC_MAX_GAIN = 1e5
AM_AVERAGE_CUTOFF = 5
AM_WINDOW = 960
AM_LOOP_BANDWIDTH = 30
AM_SEARCH_BANDWIDTH = 500


def automatic_gain(audio, levels, recovery, level=AGC_TARGET / 100):
	"""recovery: a time constant in seconds, 0 keeps the gain. level: that of the signal before, 0 after a reset"""
	decay = np.exp(-AGC_PIECE / (recovery * AUDIO_RATE)) if recovery else 1
	peaks = levels[:len(levels) // AGC_PIECE * AGC_PIECE].reshape(-1, AGC_PIECE).max(axis=1)
	# 2 ms later
	delayed = np.concatenate([np.zeros(2 * AGC_PIECE), audio])[:len(audio)]
	gains = np.full(len(audio), AGC_TARGET / (AGC_TARGET / 100))
	gain = gains[0]
	for k, peak in enumerate(peaks):
		last = level
		if recovery:
			level = max(peak, level * decay, AGC_TARGET / AGC_MAX_GAIN)
		wanted = AGC_TARGET / max(last, level)
		start = (k + 1) * AGC_PIECE
		ramp = gain + (wanted - gain) / AGC_PIECE * np.arange(AGC_PIECE)
		gains[start:start + AGC_PIECE] = ramp[:len(gains[start:start + AGC_PIECE])]
		gain = wanted
	return delayed * gains


def share(cutoff):
	return 1 - np.exp(-2 * np.pi * cutoff / AUDIO_RATE)


def demodulate_am(samples, synchronous):
	"""The audio without the carrier, and the level of the carrier at each sample"""
	average_share, smoothing_share = share(AM_AVERAGE_CUTOFF), share(AM_SEARCH_BANDWIDTH)
	natural = 2 * np.pi * AM_LOOP_BANDWIDTH / AUDIO_RATE
	phase_gain, frequency_gain = np.sqrt(2) * natural, natural ** 2
	phase = frequency = 0.0
	first = carrier = 0.0
	smoothed = 0j
	detected_sum = strength_sum = 0.0
	turn_sum = 0j
	audio, levels = np.empty(len(samples)), np.empty(len(samples))
	for i, sample in enumerate(samples.astype(complex)):
		strength = abs(sample)
		if synchronous:
			turned = sample * np.exp(-1j * phase)
			error = np.clip(turned.imag / carrier, -1, 1) if carrier > 0 else 0
			frequency += frequency_gain * error
			phase += frequency + phase_gain * error
			last = smoothed
			smoothed += smoothing_share * (turned - smoothed)
			turn_sum += smoothed * np.conj(last)
			detected = turned.real
		else:
			detected = strength
		first += average_share * (detected - first)
		carrier += average_share * (first - carrier)
		audio[i] = detected - carrier
		levels[i] = max(carrier, abs(detected) / 2)
		detected_sum += detected
		strength_sum += strength
		if (i + 1) % AM_WINDOW == 0:
			if synchronous and detected_sum < strength_sum / 2:
				frequency += np.angle(turn_sum)
			average = strength_sum / AM_WINDOW
			if average > 2 * carrier or average < carrier / 2:
				first = carrier = average
			detected_sum = strength_sum = 0.0
			turn_sum = 0j
	return audio, levels


def demodulate_nfm(channel, edge, de_emphasis_on, cut_sub_audio):
	audio = demodulate_fm(channel, AUDIO_RATE, NFM_DEVIATION).astype(complex)
	gain = 1
	highest = edge
	if de_emphasis_on:
		audio = de_emphasis(audio, AUDIO_RATE, NFM_DE_EMPHASIS)
		gain = np.hypot(1, 2 * np.pi * 1000 * NFM_DE_EMPHASIS)
		highest = min(3000, edge)
	audio = filter_band(audio, AUDIO_RATE, 100, 300 if cut_sub_audio else -highest, highest)
	return (2 * gain if cut_sub_audio else gain) * audio.real


def receive_narrow(samples, rate, offset, mode, low, high, recovery=1.0, de_emphasis_on=True, cut_sub_audio=True,
	synchronous=False, pitch=700):
	"""A whole radio in one of the modes besides WFM, without its squelch"""
	channel = down_convert(samples, rate, AUDIO_RATE, NARROW_PASSBAND, offset)
	channel = filter_band(channel, AUDIO_RATE, 100 if mode == "cw" else 300, low, high)
	if mode == "nfm":
		return demodulate_nfm(channel, high, de_emphasis_on, cut_sub_audio)
	if mode == "am":
		audio, levels = demodulate_am(channel, synchronous)
		return automatic_gain(audio, levels, recovery, 0 if recovery else AGC_TARGET / 100)
	if mode == "cw":
		channel = shift(channel, AUDIO_RATE, pitch)
	return automatic_gain(channel.real, np.abs(channel), recovery, 0 if recovery else AGC_TARGET / 100)
