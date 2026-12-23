# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""What happens to the samples between the hardware and the DSP stream"""
import numpy as np

DESIGN_STOPBAND_DB = 86


def dc_block(samples, sample_rate, block):
	"""Subtracts a line through the smoothed averages of short pieces"""
	piece_length = 256
	time_constant = 0.02
	result = np.empty(len(samples), complex)
	average = None
	for block_start in range(0, len(samples), block):
		block_end = min(block_start + block, len(samples))
		for start in range(block_start, block_end, piece_length):
			piece = samples[start:min(start + piece_length, block_end)]
			mean = piece.mean()
			if average is None:
				average = mean
			weight = 1 - np.exp(-len(piece) / sample_rate / time_constant)
			following = average + weight * (mean - average)
			result[start:start + len(piece)] = piece - average \
				- np.arange(len(piece)) * (following - average) / len(piece)
			average = following
	return result


def swap_iq(raw, component):
	"""The same bytes, with I and Q of each sample exchanged. component is the dtype of one of them."""
	return np.frombuffer(raw, component).reshape(-1, 2)[:, ::-1].tobytes()


def to_ci16(samples, full_scale):
	"""I and Q of each sample, rounded half to even like the CPU"""
	components = samples.view(np.float32) * np.float32(full_scale)
	return np.clip(np.rint(components), -32768, 32767).astype(np.int16)


def signal_level(samples):
	"""The average power, and the highest I or Q"""
	return np.mean(np.abs(samples) ** 2), max(np.abs(samples.real).max(), np.abs(samples.imag).max())


def real_signal_level(samples):
	"""The same for real int16 samples, where a carrier at full scale also has the power 1"""
	values = samples / 32768
	return 2 * np.mean(values ** 2), np.abs(values).max()


def halfband(passband, stopband_db=DESIGN_STOPBAND_DB):
	"""All coefficients, with the zeros. passband is a part of the input's sample rate"""
	transition = 0.5 - 2 * passband
	length = int(np.ceil((stopband_db - 7.95) / (2.285 * 2 * np.pi * transition))) + 1
	count = (length + 1) // 4 + 1
	distance = np.arange(-2 * count, 2 * count + 1)
	beta = 0.1102 * (stopband_db - 8.7)
	coefficients = np.sinc(distance / 2) / 2 * np.kaiser(len(distance), beta)
	coefficients[distance % 2 == 0] = 0
	coefficients *= 0.5 / coefficients.sum()
	coefficients[distance == 0] = 0.5
	return coefficients[1:-1]


def real_to_iq_exact(samples):
	"""IQ at half the rate, from real int16 samples, before it is rounded. A carrier has half its amplitude: the rest is
	in its mirror image, which is filtered out"""
	shifted = samples * np.array([1, 1j, -1, -1j])[np.arange(len(samples)) % 4]
	return np.convolve(shifted, halfband(0.95 / 4))[:len(samples):2]


def real_to_iq(samples):
	"""The same as ci16"""
	return to_ci16(real_to_iq_exact(samples).astype(np.complex64), 1)


def pack_real(samples):
	"""The upper 12 bits of real int16 samples as the Airspy sends them, without a sign: a stream of bits, the highest
	one first, in 32-bit words whose lowest byte comes first"""
	values = samples.astype(int) // 16 + 2048
	bits = values[:, None] >> np.arange(11, -1, -1) & 1
	return np.packbits(bits.astype(np.uint8)).view(">u4").astype("<u4").view(np.uint8)


def cascade_coefficients(factor):
	stages = []
	while factor > 1:
		stages.append(halfband(0.45 / factor))
		factor //= 2
	return stages


def decimate(samples, factor):
	for coefficients in cascade_coefficients(factor):
		samples = np.convolve(samples, coefficients)[1:len(samples):2]
	return samples


def shift(samples, rate, hz, start=0):
	return samples * np.exp(2j * np.pi * ((np.arange(len(samples)) + start) * hz / rate % 1))


def decimate_around(samples, rate, factor, center):
	"""Keeps the part of the span around center, in Hz, instead of its middle"""
	return decimate(shift(samples, rate, -center), factor)


def decimation_response(factor, frequency):
	"""The gain of the whole cascade for frequencies given as a part of the input's sample rate"""
	gain = np.ones(len(frequency))
	rate = 1
	for coefficients in cascade_coefficients(factor):
		middle = len(coefficients) // 2
		position = np.arange(len(coefficients)) - middle
		gain *= np.array([(coefficients * np.cos(2 * np.pi * f / rate * position)).sum() for f in frequency])
		rate /= 2
	return gain
