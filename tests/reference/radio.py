# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""What a radio does with the DSP stream"""
import numpy as np

from . import front_end, noise, resampler

BAND_STOPBAND_DB = 82
USABLE_SHARE = 0.45
DE_EMPHASIS_MATCHED = 15_000


def decimation(input_rate, output_rate, passband):
	"""Before the resampler, by a power of two"""
	factor = 1
	while input_rate / (2 * factor) >= max(output_rate, passband / USABLE_SHARE):
		factor *= 2
	return factor


def down_convert(samples, input_rate, output_rate, passband, clean, center):
	factor = decimation(input_rate, output_rate, passband)
	rate = input_rate / factor
	kept = min(clean, USABLE_SHARE * rate) / input_rate
	samples = front_end.decimate(samples, factor, kept, -center / input_rate)
	return resampler.resample(samples, rate, output_rate, min(passband, USABLE_SHARE * min(rate, output_rate)))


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


WFM_CHANNEL_RATE = 384_000
PILOT = 19_000
PILOT_PIECE = 32
PILOT_LOOP_BANDWIDTH = 10
PILOT_SMOOTHING = 500
PILOT_AVERAGE_CUTOFF = 5
NOMINAL_PILOT = 0.09
PILOT_FOR_STEREO = 0.03
PILOT_FOR_MONO = 0.02
STEREO_BLEND = 0.02


def decode_stereo(multiplex, enabled=True):
	"""Left and right as the real and the imaginary part, before the audio filter. The loop follows the pilot once for
	each piece of 32 samples."""
	rate = WFM_CHANNEL_RATE
	piece_rate = rate / PILOT_PIECE
	natural = 2 * np.pi * PILOT_LOOP_BANDWIDTH / piece_rate
	phase_gain, frequency_gain = np.sqrt(2) * natural, natural ** 2
	smoothing_share = 1 - np.exp(-2 * np.pi * PILOT_SMOOTHING / piece_rate)
	average_share = 1 - np.exp(-2 * np.pi * PILOT_AVERAGE_CUTOFF / piece_rate)
	turn = np.pi * 2 * PILOT / rate
	difference_gain = np.float32(turn / np.sin(turn))
	blend_step = np.float32(1 / (STEREO_BLEND * rate))
	if not enabled:
		return multiplex.astype(complex) * (1 + 1j)
	phase = 0.0
	frequency = 2 * np.pi * PILOT * PILOT_PIECE / rate
	smoothed = average = 0j
	stereo = False
	blend = np.float32(0)
	result = np.empty(len(multiplex), np.complex64)
	steps = np.arange(PILOT_PIECE)
	for start in range(0, len(multiplex), PILOT_PIECE):
		piece = multiplex[start:start + PILOT_PIECE].astype(np.float64)
		oscillator = np.exp(1j * (phase + frequency / PILOT_PIECE * steps[:len(piece)]))
		blend_steps = np.arange(1, len(piece) + 1) * (blend_step if stereo else -blend_step)
		blends = np.clip(blend + blend_steps, 0, 1).astype(np.float32)
		blend = blends[-1]
		doubled = (4 * oscillator.imag * oscillator.real).astype(np.float32)
		difference = blends * difference_gain * doubled * piece.astype(np.float32)
		result[start:start + len(piece)] = (piece + difference) + 1j * (piece - difference)
		if len(piece) < PILOT_PIECE:
			break
		mixed = np.sum(piece * oscillator.conj()) / PILOT_PIECE
		smoothed += smoothing_share * (mixed - smoothed)
		pilot = 1j * smoothed
		error = np.clip(pilot.imag / (NOMINAL_PILOT / 2), -1, 1)
		frequency += frequency_gain * error
		phase = np.remainder(phase + frequency + phase_gain * error, 2 * np.pi)
		average += average_share * (pilot - average)
		in_phase, crosswise = 2 * average.real, 2 * abs(average.imag)
		if not stereo:
			stereo = in_phase > PILOT_FOR_STEREO and crosswise < in_phase / 2
		else:
			stereo = in_phase > PILOT_FOR_MONO and crosswise < in_phase
	return result


def receive_wfm(samples, rate, offset, filter_width=200_000, time_constant=50e-6, stereo=True):
	"""A whole radio, with the audio of an FM station: left in the real part, right in the imaginary part"""
	channel = down_convert(samples, rate, WFM_CHANNEL_RATE, 140_000, 140_000, offset)
	channel = filter_band(channel, WFM_CHANNEL_RATE, 30_000, -filter_width / 2, filter_width / 2)
	levels = demodulate_fm(channel, WFM_CHANNEL_RATE, 75_000)
	channels = decode_stereo(levels, stereo)
	decimated = front_end.decimate(channels, 4, 19_000 / WFM_CHANNEL_RATE)
	audio = resampler.resample(decimated, WFM_CHANNEL_RATE / 4, 48_000, 15_000, stopband=19_000)
	return de_emphasis(audio, 48_000, time_constant)


AUDIO_RATE = 48_000
NARROW_PASSBAND = 20_000
NFM_DEVIATION = 5_000
NFM_DE_EMPHASIS = 750e-6
AGC_TARGET = 0.5
AGC_PIECE = 48
AGC_MAX_GAIN = 1e5
AGC_START_GAIN = 100
AM_AVERAGE_CUTOFF = 5
AM_WINDOW = 960
# The carrier slides to a new level over 5 ms
AM_JUMP_CUTOFF = 200
AM_JUMP_SAMPLES = 240
AM_LOOP_BANDWIDTH = 30
AM_SEARCH_BANDWIDTH = 500


def automatic_gain(audio, levels, hang=0.0, decay=1.0, max_gain=AGC_MAX_GAIN, fixed_gain=None, level=AGC_TARGET / 100,
	changes=()):
	"""hang and decay in seconds, decay as a time constant. max_gain and fixed_gain linear; fixed_gain None for the
	automatic gain. level: that of the signal before, 0 after a reset. changes: (sample, {name: value}) in order, new
	settings for the pieces that end after that sample"""
	settings = {"hang": hang, "decay": decay, "max_gain": max_gain, "fixed_gain": fixed_gain}
	peaks = levels[:len(levels) // AGC_PIECE * AGC_PIECE].reshape(-1, AGC_PIECE).max(axis=1)
	# 2 ms later
	delayed = np.concatenate([np.zeros(2 * AGC_PIECE), audio])[:len(audio)]
	gains = np.full(len(audio), float(AGC_START_GAIN))
	gain = gains[0]
	holding = 0
	for k, peak in enumerate(peaks):
		start = (k + 1) * AGC_PIECE
		while changes and start > changes[0][0]:
			settings.update(changes[0][1])
			changes = changes[1:]
		hang_pieces = round(settings["hang"] * AUDIO_RATE / AGC_PIECE)
		holding = min(holding, hang_pieces)
		last = level
		if settings["fixed_gain"] is not None:
			level, holding = AGC_TARGET / settings["fixed_gain"], 0
			wanted = settings["fixed_gain"]
		else:
			if peak >= level:
				level, holding = peak, hang_pieces
			elif holding:
				holding -= 1
			else:
				level = max(level * np.exp(-AGC_PIECE / (settings["decay"] * AUDIO_RATE)), peak)
			level = max(level, AGC_TARGET / settings["max_gain"])
			wanted = AGC_TARGET / max(last, level)
		ramp = gain + (wanted - gain) / AGC_PIECE * np.arange(AGC_PIECE)
		gains[start:start + AGC_PIECE] = ramp[:len(gains[start:start + AGC_PIECE])]
		gain = wanted
	return delayed * gains


def share(cutoff):
	return 1 - np.exp(-2 * np.pi * cutoff / AUDIO_RATE)


def demodulate_am(samples, synchronous):
	"""The audio without the carrier, and the level of the carrier at each sample"""
	average_share, smoothing_share = share(AM_AVERAGE_CUTOFF), share(AM_SEARCH_BANDWIDTH)
	jump_share = share(AM_JUMP_CUTOFF)
	jump_left = 0
	natural = 2 * np.pi * AM_LOOP_BANDWIDTH / AUDIO_RATE
	phase_gain, frequency_gain = np.sqrt(2) * natural, natural ** 2
	phase = frequency = 0.0
	first = carrier = window_strength = 0.0
	smoothed = 0j
	detected_sum = strength_sum = 0.0
	turn_sum = 0j
	audio, levels = np.empty(len(samples)), np.empty(len(samples))
	for i, sample in enumerate(samples.astype(complex)):
		strength = abs(sample)
		if synchronous:
			turned = sample * np.exp(-1j * phase)
			error = np.clip(turned.imag / window_strength, -1, 1) if window_strength > 0 else 0
			frequency += frequency_gain * error
			phase += frequency + phase_gain * error
			last = smoothed
			smoothed += smoothing_share * (turned - smoothed)
			turn_sum += smoothed * np.conj(last)
			detected = turned.real
		else:
			detected = strength
		first += average_share * (detected - first)
		carrier += (jump_share if jump_left > 0 else average_share) * (first - carrier)
		jump_left = max(jump_left - 1, 0)
		audio[i] = detected - carrier
		levels[i] = max(carrier, abs(detected) / 2)
		detected_sum += detected
		strength_sum += strength
		if (i + 1) % AM_WINDOW == 0:
			if synchronous and detected_sum < strength_sum / 2:
				frequency += np.angle(turn_sum)
			# Noise alone moves the average of the part in phase a little around 0: small against the strength
			average = detected_sum / AM_WINDOW
			window_strength = strength_sum / AM_WINDOW
			change = abs(average - carrier)
			if change > max(average, carrier) / 2 and change > window_strength / 4:
				first = average
				jump_left = AM_JUMP_SAMPLES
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


def receive_narrow(samples, rate, offset, mode, low, high, agc=None, de_emphasis_on=True, cut_sub_audio=True,
	synchronous=False, pitch=700, blanker=None, notch=None, reduction=None, peak_filter=True):
	"""A whole radio in one of the modes besides WFM, without its squelch. agc: the arguments of automatic_gain().
	blanker, notch and reduction are those of the mode's defaults when None."""
	ssb = mode in ("usb", "lsb")
	blanker = mode != "am" if blanker is None else blanker
	notch = ssb if notch is None else notch
	reduction = ("Low" if ssb else "Off") if reduction is None else reduction
	# The radio resets its gain when it starts
	agc = {**(agc or {}), "level": 0}
	channel = down_convert(samples, rate, AUDIO_RATE, NARROW_PASSBAND, AUDIO_RATE / 2, offset)
	if mode != "nfm":
		channel = noise.blank_noise(channel, AUDIO_RATE, blanker)
	channel = filter_band(channel, AUDIO_RATE, 100 if mode == "cw" else 300, low, high)
	if mode == "nfm":
		return demodulate_nfm(channel, high, de_emphasis_on, cut_sub_audio)
	if mode == "am":
		audio, levels = demodulate_am(channel, synchronous)
		audio = automatic_gain(audio, levels, **agc)
		return noise.spectral_filter(audio.astype(complex), AUDIO_RATE, notch).real
	if mode == "cw":
		if peak_filter:
			channel = noise.peak_filter(channel, AUDIO_RATE)
		channel = front_end.shift(channel, AUDIO_RATE, pitch)
	else:
		channel = noise.spectral_filter(channel, AUDIO_RATE, notch, reduction)
	return automatic_gain(channel.real, np.abs(channel), **agc)
