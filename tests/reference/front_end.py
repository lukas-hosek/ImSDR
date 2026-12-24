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


def least_squares_filter(factor, passband, length):
	"""The even filter with the least squared error in the passband and in the bands that are folded onto it"""
	place = np.arange(length // 2) + 0.5

	def products(low, high):
		"""The integrals of the products of every two cosines over a band"""
		def up_to(end):
			return end / 2 * (np.sinc(2 * end * (place[:, None] - place)) + np.sinc(2 * end * (place[:, None] + place)))
		return up_to(high) - up_to(low)

	matrix = products(0, passband) + 1e-6 * passband * products(0, 0.5)
	for band in range(1, factor // 2 + 1):
		matrix += 300 * products(band / factor - passband, min(band / factor + passband, 0.5))
	half = np.linalg.solve(matrix, passband * np.sinc(2 * passband * place))
	return np.concatenate([half[::-1], half]) / (2 * half.sum())


def response(coefficients, frequency):
	"""The gain of a symmetric filter"""
	distance = np.arange(len(coefficients)) - (len(coefficients) - 1) / 2
	return np.cos(2 * np.pi * np.outer(frequency, distance)) @ coefficients


def folded_bands(factor, passband, count=49):
	"""The frequencies that are folded onto the passband"""
	return np.concatenate([band / factor + np.linspace(-passband, passband, count)
		for band in range(1, factor // 2 + 1)])


def decimation_filter(factor, passband):
	"""The shortest one, in steps of 4, that suppresses only what would be folded onto the passband"""
	length = max(4, factor)
	while True:
		coefficients = least_squares_filter(factor, passband, length)
		if np.abs(response(coefficients, np.linspace(0, passband, 25)) - 1).max() <= 0.00115 \
				and np.abs(response(coefficients, folded_bands(factor, passband))).max() <= 6.3e-5:
			return coefficients
		length += 4


def decimation_steps(factor, passband):
	"""The factor and the coefficients of each step. passband is a part of the input's rate."""
	steps = []
	while factor > 1:
		step = max([step for step in (2, 4, 8) if factor % step == 0 and passband * step <= 0.15], default=1)
		coefficients = decimation_filter(step, passband) if step > 1 else halfband(passband)
		step = max(step, 2)
		steps.append((step, coefficients))
		factor //= step
		passband *= step
	return steps


def shift(samples, rate, hz, start=0):
	return samples * np.exp(2j * np.pi * ((np.arange(len(samples)) + start) * hz / rate % 1))


def decimate(samples, factor, passband=None, shift_by=0):
	"""passband and shift_by are parts of the input's rate"""
	steps = decimation_steps(factor, 0.45 / factor if passband is None else passband)
	# The phase is that of the sample in the middle of the first filter, at its first result
	first_factor, first = steps[0] if steps else (1, [1])
	start = len(first) // 2 - first_factor if len(first) % 2 == 0 else 0
	samples = shift(samples, 1, shift_by, start)
	for step, coefficients in steps:
		samples = np.convolve(samples, coefficients)[step - 1:len(samples):step]
	return samples


def decimate_around(samples, rate, factor, center):
	"""Keeps the part of the span around center, in Hz, instead of its middle"""
	return decimate(samples, factor, shift_by=-center / rate)


def decimation_response(factor, frequency, passband=None):
	"""The gain of all steps for frequencies given as a part of the input's sample rate"""
	gain = np.ones(len(frequency))
	rate = 1
	for step, coefficients in decimation_steps(factor, 0.45 / factor if passband is None else passband):
		gain *= response(coefficients, frequency * rate)
		rate *= step
	return gain
