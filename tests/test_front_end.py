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


@pytest.mark.parametrize("block", BLOCKS)
@pytest.mark.parametrize("factor", [1, 2, 4, 16])
def test_decimation(run_dsp, factor, block):
	samples = noise(40_000)
	result = run_dsp("decimate", samples, np.complex64, factor=factor, block=block)
	expected = front_end.decimate(samples.astype(complex), factor)
	assert len(result) == 40_000 // factor
	assert np.abs(result - expected).max() < 3e-6


@pytest.mark.parametrize("factor", [2, 4, 8, 16])
def test_decimation_keeps_the_passband_and_suppresses_the_rest(factor):
	passband = np.linspace(0, 0.45 / factor, 200)
	assert np.abs(db(front_end.decimation_response(factor, passband))).max() < 0.01

	# Everything that would be folded onto the passband, around each multiple of the new rate
	folded = np.concatenate([i / factor + np.linspace(-0.45, 0.45, 400) / factor for i in range(1, factor // 2 + 1)])
	assert db(front_end.decimation_response(factor, np.minimum(folded, 1 - folded))).max() < -78


def test_strong_signal_outside_is_gone(run_dsp):
	"""The same with the real code: a full-scale tone that would be folded to 0.3 of the new rate"""
	time = np.arange(200_000)
	for frequency in (1.3 / 8, 2.3 / 8, 3.3 / 8, -0.7 / 8):
		tone = np.exp(2j * np.pi * frequency * time).astype(np.complex64)
		result = run_dsp("decimate", tone, np.complex64, factor=8, block=131_072)
		assert db(result[200:]).max() < -78
