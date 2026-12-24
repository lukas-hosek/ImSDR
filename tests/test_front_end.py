# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""Compares the front-end with its reference, and checks what it promises"""
import numpy as np
import pytest

from .reference import front_end
from .signals import sigmf

BLOCKS = [131_072, 1000, 7]


def noise(count, seed=1):
	random = np.random.default_rng(seed)
	return (random.normal(size=count) + 1j * random.normal(size=count)).astype(np.complex64)


def db(value):
	return 20 * np.log10(np.abs(value) + 1e-30)


@pytest.mark.parametrize("swap", [False, True], ids=["normal", "swapped"])
@pytest.mark.parametrize("data_type", sigmf.DATA_TYPES)
def test_conversion(run_dsp, data_type, swap):
	raw = sigmf.to_bytes(0.5 * noise(1003), data_type)
	format_number = list(sigmf.DATA_TYPES).index(data_type)
	result = run_dsp("convert", np.frombuffer(raw, np.uint8), np.complex64, format=format_number, swap=int(swap),
		block=800)
	expected = sigmf.from_bytes(raw, data_type)
	if swap:
		expected = expected.imag + 1j * expected.real
	assert np.array_equal(result, expected)


@pytest.mark.parametrize("full_scale", [16384, 32767])
@pytest.mark.parametrize("block", [1000, 7])
def test_conversion_to_ci16(run_dsp, full_scale, block):
	"""Rounded, and what doesn't fit gets the highest or lowest value"""
	samples = np.concatenate([0.7 * noise(1003), [1.5 + 0j, -1.5 - 1e9j, 0.5 / full_scale - 1.5j / full_scale]])
	samples = samples.astype(np.complex64)
	result = run_dsp("convert_to_ci16", samples, np.int16, full_scale=full_scale, block=block)
	expected = front_end.to_ci16(samples, full_scale)
	assert np.array_equal(result, expected)


@pytest.mark.parametrize("data_type", sigmf.DATA_TYPES)
@pytest.mark.parametrize("block", [8000, 56])
def test_swapped_bytes(run_dsp, data_type, block):
	"""For a file, samples are turned upright in their own format"""
	raw = sigmf.to_bytes(0.5 * noise(1003), data_type)
	format_number = list(sigmf.DATA_TYPES).index(data_type)
	result = run_dsp("swap_iq", np.frombuffer(raw, np.uint8), np.uint8, format=format_number, block=block)
	assert result.tobytes() == front_end.swap_iq(raw, sigmf.DATA_TYPES[data_type])


def test_broken_floats_are_dropped(run_dsp):
	"""They would stay in some of the filters forever"""
	samples = np.array([1, np.nan, 2j, complex(np.inf, 1), 3, complex(1, -np.inf), 1e30, 4], np.complex64)
	result = run_dsp("convert", samples, np.complex64, format=3, swap=0, block=64)
	assert np.array_equal(result, np.array([1, 0, 2j, 1j, 3, 1, 0, 4], np.complex64))


def test_swapping_turns_the_spectrum_around(run_dsp):
	"""A tone above the centre ends up at the same distance below it"""
	tone = np.exp(2j * np.pi * 0.1 * np.arange(1000)).astype(np.complex64)
	result = run_dsp("convert", tone, np.complex64, format=3, swap=1, block=8000)
	assert np.allclose(result[1:] / result[:-1], np.exp(-2j * np.pi * 0.1), atol=1e-5)


@pytest.mark.parametrize("block", BLOCKS)
def test_signal_level(run_dsp, block):
	samples = 0.3 * noise(50_001)
	result = run_dsp("measure_level", samples, np.float32, block=block).reshape(-1, 2)
	expected = [front_end.signal_level(samples[start:start + block]) for start in range(0, len(samples), block)]
	assert np.allclose(result, expected, rtol=1e-5)


@pytest.mark.parametrize("place", range(9))
def test_peak_is_found_everywhere(run_dsp, place):
	for value in (0.9, -0.9, 0.9j, -0.9j):
		samples = np.full(9, 0.1 - 0.1j, np.complex64)
		samples[place] = value
		assert run_dsp("measure_level", samples, np.float32, block=9)[1] == np.float32(0.9)


def test_carrier_at_full_scale_has_the_level_1(run_dsp):
	tone = np.exp(2j * np.pi * 0.01 * np.arange(100_000)).astype(np.complex64)
	assert np.allclose(run_dsp("measure_level", tone, np.float32, block=100_000), [1, 1], rtol=1e-5)


@pytest.mark.parametrize("block", BLOCKS)
def test_dc_block(run_dsp, block):
	samples = 0.1 * noise(50_001) + np.complex64(0.2 - 0.1j)
	result = run_dsp("dc_block", samples, np.complex64, rate=1_000_000, block=block)
	assert np.abs(result - front_end.dc_block(samples.astype(complex), 1_000_000, block)).max() < 1e-6


def test_dc_block_removes_only_the_centre(run_dsp):
	rate = 2_000_000
	time = np.arange(2 * rate) / rate
	signal = 0.1 * np.exp(2j * np.pi * 200 * time)
	result = run_dsp("dc_block", (signal + 0.05).astype(np.complex64), np.complex64, rate=rate, block=131_072)
	spectrum = np.fft.fft(result[rate:]) / rate
	assert db(spectrum[0]) < -80
	assert db(spectrum[200]) == pytest.approx(-20, abs=0.1)


# The factor, and how far the kept band reaches as a part of the new rate: of the front-end, and of the channels of
# radios. Between them, they have steps of every size.
DECIMATIONS = [(1, 0.45), (2, 0.45), (4, 0.45), (8, 0.45), (16, 0.45), (4, 0.23), (16, 0.224), (32, 0.224), (32, 0.27),
	(128, 0.256), (256, 0.256), (8, 0.01)]


def decimate(run_dsp, samples, factor, share, shift=0, block=131_072):
	return run_dsp("decimate", samples, np.complex64, factor=factor, passband=share / factor, shift=shift, block=block)


@pytest.mark.parametrize("block", BLOCKS)
@pytest.mark.parametrize("shift", [0, 0.123, -0.4])
@pytest.mark.parametrize("factor, share", DECIMATIONS)
def test_decimation(run_dsp, factor, share, shift, block):
	samples = noise(40_000)
	result = decimate(run_dsp, samples, factor, share, shift, block)
	expected = front_end.decimate(samples.astype(complex), factor, share / factor, shift)
	assert len(result) == 40_000 // factor
	assert np.abs(result - expected).max() < 3e-6


@pytest.mark.parametrize("factor, share", DECIMATIONS[1:])
def test_decimation_keeps_the_passband_and_suppresses_the_rest(factor, share):
	passband = share / factor
	gain = front_end.decimation_response(factor, np.linspace(0, passband, 200), passband)
	assert np.abs(db(gain)).max() < 0.015
	folded = front_end.folded_bands(factor, passband, 400)
	assert db(front_end.decimation_response(factor, folded, passband)).max() < -78
	# Not even what is left for later filters gets stronger
	assert db(front_end.decimation_response(factor, np.linspace(0, 0.5, 20_000), passband)).max() < 0.03


@pytest.mark.parametrize("shift", [0, 0.2])
@pytest.mark.parametrize("share", [0.45, 0.2])
def test_strong_signal_outside_is_gone(run_dsp, share, shift):
	"""The same with the real code: a full-scale tone that would be folded to two thirds of the passband"""
	time = np.arange(200_000)
	for multiple in (1, 2, 3, -1):
		frequency = (multiple + 0.66 * share) / 8 - shift
		tone = np.exp(2j * np.pi * frequency * time).astype(np.complex64)
		assert db(decimate(run_dsp, tone, 8, share, shift)[200:]).max() < -78


# Whole pieces of the converter, some that are left over, and those that are too short for one
REAL_BLOCKS = [131_072, 98_304, 4096, 1808, 1792, 1776, 240, 16]


def real_noise(count, deviation, seed=1):
	values = np.random.default_rng(seed).normal(0, deviation, count)
	return np.clip(np.rint(values), -32768, 32767).astype(np.int16)


def to_12_bits(values):
	"""What a converter with 12 bits makes of the values, as int16. The noise that is added makes its error noise too,
	instead of weak carriers"""
	dither = np.random.default_rng(2).uniform(-0.5, 0.5, (2, len(values))).sum(axis=0)
	return (np.clip(np.rint(values / 16 + dither), -2048, 2047) * 16).astype(np.int16)


def real_tone(frequency, count, amplitude=32767):
	"""frequency is a part of the sample rate"""
	return np.rint(amplitude * np.cos(2 * np.pi * frequency * np.arange(count) + 0.3)).astype(np.int16)


def to_complex(components):
	return components[::2] / 32768 + 1j * components[1::2] / 32768


@pytest.mark.parametrize("block", REAL_BLOCKS)
@pytest.mark.parametrize("deviation", [3000, 30_000], ids=["normal", "too strong"])
def test_real_samples_become_iq(run_dsp, block, deviation):
	samples = to_12_bits(real_noise(200_000, deviation))
	result = run_dsp("real_to_iq", samples, np.int16, block=block, skipped=-1)
	assert len(result) == len(samples)
	exact = front_end.real_to_iq_exact(samples)
	error = result[::2] - np.clip(exact.real, -32768, 32767)
	# Rounding alone has 0.5 and 0.289. The coefficients have 16 bits, so results near the middle may go the other way.
	assert np.abs(error).max() < 0.75 and np.sqrt(np.mean(error ** 2)) < 0.3
	assert np.array_equal(result[1::2], exact.imag)
	assert (np.abs(exact.real).max() > 32768) == (deviation == 30_000)


def test_lowest_bits_of_real_samples_do_not_count(run_dsp):
	samples = to_12_bits(real_noise(4096, 3000))
	noisy = samples + np.random.default_rng(3).integers(0, 16, len(samples), np.int16)
	assert np.array_equal(run_dsp("real_to_iq", samples, np.int16, block=4096, skipped=-1),
		run_dsp("real_to_iq", noisy, np.int16, block=4096, skipped=-1))


@pytest.mark.parametrize("block", [147_456, 18_432, 24])
def test_packed_real_samples(run_dsp, block):
	"""block is in bytes. The last one has all the samples when there is only one"""
	samples = np.concatenate([to_12_bits(real_noise(98_304 - 32, 12_000)), np.repeat([-32768, 32752], 16)])
	samples = samples.astype(np.int16)
	result = run_dsp("unpack_real", front_end.pack_real(samples), np.uint8, block=block).tobytes()
	assert np.array_equal(np.frombuffer(result[:-8], np.int16), samples)
	expected = front_end.real_signal_level(samples[-block // 3 * 2:])
	assert np.allclose(np.frombuffer(result[-8:], np.float32), expected, rtol=1e-6)


@pytest.mark.parametrize("value", [-2048, 2047])
def test_level_of_packed_samples_at_the_limit(run_dsp, value):
	samples = np.full(8192, 16 * value, np.int16)
	result = run_dsp("unpack_real", front_end.pack_real(samples), np.uint8, block=12_288).tobytes()
	assert np.allclose(np.frombuffer(result[-8:], np.float32), [2 * (value / 2048) ** 2, abs(value) / 2048], rtol=1e-6)


def test_real_samples_that_nobody_takes(run_dsp):
	"""What comes after a block without a result is the same as if it had had one"""
	samples = to_12_bits(real_noise(40_960, 3000))
	everything = run_dsp("real_to_iq", samples, np.int16, block=4096, skipped=-1)
	result = run_dsp("real_to_iq", samples, np.int16, block=4096, skipped=3)
	assert np.array_equal(result, np.concatenate([everything[:3 * 4096], everything[4 * 4096:]]))


@pytest.mark.parametrize("place", [-0.475, -0.3, -0.01, 0, 0.01, 0.2, 0.475])
def test_real_carrier_becomes_upright_and_has_no_image(run_dsp, place):
	"""The tuner delivers the spectrum mirrored, around a quarter of the rate: what was received above the centre is
	below it. place is where it was received, as a part of the new rate"""
	count = 10_000
	samples = to_12_bits(real_tone(0.25 - place / 2, 2 * count + 4000, 32_000))
	samples = samples[:len(samples) // 16 * 16]
	iq = to_complex(run_dsp("real_to_iq", samples, np.int16, block=4096, skipped=-1))[1000:1000 + count]
	spectrum = np.fft.fft(iq) / count
	carrier = round(place * count) % count
	assert db(spectrum[carrier]) == pytest.approx(db(16_000 / 32768), abs=0.01)
	spectrum[carrier] = 0
	assert db(spectrum).max() < -6.02 - 78


def test_clipped_real_signal_is_not_limited_again(run_dsp):
	"""In the Airspy R2, strong signals clip at 0.66 of the converter's full scale. That makes them flat, and I goes
	far beyond their peaks. Limiting it would make mirror images, because Q stays as it is"""
	time = np.arange(48_000)
	phases = np.random.default_rng(1).uniform(0, 2 * np.pi, 6)
	stations = zip([0.41, 0.31, 0.29, 0.17, 0.14, 0.04], phases)
	signal = sum(np.cos(2 * np.pi * frequency * time + phase) for frequency, phase in stations)
	samples = np.rint(np.clip(signal, -0.66, 0.66) * 32768).astype(np.int16)
	iq = to_complex(run_dsp("real_to_iq", samples, np.int16, block=4000, skipped=-1))
	assert np.abs(iq.imag).max() == pytest.approx(0.33, abs=0.001)
	# With the amplitude of the input, I would need twice as much
	assert 0.5 < np.abs(iq.real).max() < 0.9


@pytest.mark.parametrize("block", [131_072, 1000, 7])
def test_real_signal_level(run_dsp, block):
	samples = real_noise(50_001, 8000)
	result = run_dsp("measure_real_level", samples, np.float32, block=block).reshape(-1, 2)
	expected = [front_end.real_signal_level(samples[i:i + block]) for i in range(0, len(samples), block)]
	assert np.allclose(result, expected, rtol=1e-5)


def test_real_carrier_at_full_scale_has_the_level_1(run_dsp):
	level = run_dsp("measure_real_level", real_tone(0.01, 100_000), np.float32, block=100_000)
	# None of its samples is exactly at the peak
	assert np.allclose(level, [1, 1], rtol=1e-3)


# At each rate of the Airspy R2 in MS/s and with each decimation: how far the kept centre is above that of the span
KEPT_PARTS = [(rate * 1e6, factor, rate * 1e6 / 2 - 0.9e6 - rate * 1e6 / factor / 2)
	for rate in (12, 10, 6) for factor in (2, 4, 8, 16)]


def keep_around(run_dsp, samples, rate, factor, center):
	"""What the front-end does with the IQ of real samples"""
	iq = to_complex(run_dsp("real_to_iq", samples, np.int16, block=98_304, skipped=-1)).astype(np.complex64)
	return decimate(run_dsp, iq, factor, 0.45, -center / rate, 49_152)


@pytest.mark.parametrize("rate, factor, center", KEPT_PARTS)
def test_part_near_the_upper_edge(run_dsp, rate, factor, center):
	samples = to_12_bits(real_noise(400_000, 3000))
	result = keep_around(run_dsp, samples, rate, factor, center)
	expected = front_end.decimate_around(to_complex(front_end.real_to_iq(samples)), rate, factor, center)
	assert len(result) == len(expected) == 200_000 // factor
	assert np.abs(result - expected).max() < 4e-5  # one step of ci16 is 3e-5


@pytest.mark.parametrize("rate, factor, center", KEPT_PARTS)
def test_carriers_around_the_part_near_the_upper_edge(run_dsp, rate, factor, center):
	"""Those inside stay where they are, and nothing is left of the others"""
	kept_rate = rate / factor

	def receive(offset):
		"""A carrier at this distance from the centre of the span, as the tuner delivers it"""
		samples = to_12_bits(real_tone(0.25 - offset / rate / 2, 400_000, 32_000))
		return keep_around(run_dsp, samples, rate, factor, center)[1000:]

	def strongest_line(samples):
		"""In dB. The noise of 12 bits is stronger than the limit if it is taken together."""
		return db(np.fft.fft(samples * np.hanning(len(samples)))).max() - db(len(samples) / 2)

	for place in (-0.45, -0.2, 0.45):
		result = receive(center + place * kept_rate)
		expected = front_end.shift(np.ones(len(result)), 1, place)
		carrier = np.mean(result * expected.conj())
		assert db(carrier) == pytest.approx(db(16_000 / 32768), abs=0.02)
		assert strongest_line(result - carrier * expected) < db(carrier) - 78
	# Up to where they would be folded onto the inner 90%, and the other end of the span
	for offset in (center - 0.55 * kept_rate, center + 0.55 * kept_rate, -0.4 * rate):
		assert strongest_line(receive(offset)) < -6.02 - 78


@pytest.mark.parametrize("value", [32767, -32768])
@pytest.mark.parametrize("place", range(9))
def test_real_peak_is_found_everywhere(run_dsp, place, value):
	samples = np.full(9, 100, np.int16)
	samples[place] = value
	assert run_dsp("measure_real_level", samples, np.float32, block=9)[1] == abs(value) / 32768
