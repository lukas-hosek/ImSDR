# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""Compares the spectrum that the GPU calculates with numpy, on the installed GPU and on a driver for the CPU"""
import numpy as np
import pytest

from .reference import spectrum

SIZES = [2 ** exponent for exponent in range(10, 19)]
RATE = 2_000_000


def noise(count, seed=1):
	random = np.random.default_rng(seed)
	return (random.normal(size=count) + 1j * random.normal(size=count)).astype(np.complex64) / 4


def run(run_gpu, samples, size, window="blackman_harris", rate=RATE, line_rate=25, block=40_000):
	"""The lines of the GPU and those of numpy"""
	expected = spectrum.lines(samples.astype(complex), size, window, rate, line_rate)
	result = run_gpu("spectrum", samples, np.float32, size=size, window=list(spectrum.WINDOWS).index(window),
		rate=rate, line_rate=line_rate, block=block, retune=0, count=len(expected))
	return result.reshape(-1, size), expected


def run_short_stretches(run_gpu, samples, stretch, size, window="blackman_harris", rate=RATE, line_rate=25):
	"""The same, with a retune after every stretch"""
	expected = spectrum.lines_of_short_stretches(samples.astype(complex), stretch, size, window, rate, line_rate)
	result = run_gpu("spectrum", samples, np.float32, size=size, window=list(spectrum.WINDOWS).index(window),
		rate=rate, line_rate=line_rate, block=stretch, retune=1, count=len(expected))
	return result.reshape(-1, size), expected


def assert_equal(result, expected, tolerance=3e-6):
	assert result.shape == expected.shape
	# The rounding errors of a transform are spread over all frequencies, so they are compared with the average power
	average = np.sqrt(expected.mean(axis=1, keepdims=True))
	error = (np.abs(np.sqrt(result) - np.sqrt(expected)) / average).max()
	print(f"largest error: {error:.2e}")
	assert error < tolerance


# The GPU interpolates the window of a short stretch. With the smallest sizes, that shows at about -105 dB.
SHORT_STRETCH_TOLERANCE = 1e-5


@pytest.mark.parametrize("size", SIZES)
def test_size(run_gpu, size):
	assert_equal(*run(run_gpu, noise(max(2 * size, 2 * RATE // 25)), size))


@pytest.mark.parametrize("window", spectrum.WINDOWS)
def test_window(run_gpu, window):
	assert_equal(*run(run_gpu, noise(200_000), 4096, window))


@pytest.mark.parametrize("block", [1000, 131_072, 500_000])
def test_block_lengths(run_gpu, block):
	"""Many blocks for one transform, and blocks with several lines"""
	assert_equal(*run(run_gpu, noise(1_000_000), 65_536, line_rate=100, block=block))


def test_more_lines_than_a_quarter_of_the_transforms(run_gpu):
	result, expected = run(run_gpu, noise(80_000), 16_384, rate=125_000, line_rate=100, block=8192)
	assert len(result) > 50
	assert_equal(result, expected)


def test_longer_than_the_ring(run_gpu):
	assert_equal(*run(run_gpu, noise(5_000_000), 1024, line_rate=10, block=131_072))


@pytest.mark.parametrize("stretch, size", [(1024, 2048), (2047, 2048), (3072, 16_384), (12_288, 65_536),
	(49_152, 65_536), (1025, 262_144), (200_001, 262_144)])
def test_short_stretches(run_gpu, stretch, size):
	"""While the SDR is retuned all the time, there are never enough samples for a whole transform"""
	result, expected = run_short_stretches(run_gpu, noise(1_000_000), stretch, size)
	assert len(expected) >= 4
	assert_equal(result, expected, SHORT_STRETCH_TOLERANCE)


@pytest.mark.parametrize("window", spectrum.WINDOWS)
def test_window_of_a_short_stretch(run_gpu, window):
	assert_equal(*run_short_stretches(run_gpu, noise(200_000), 2000, 2048, window), SHORT_STRETCH_TOLERANCE)


def test_level_and_dynamic_range_of_a_short_stretch(run_gpu):
	"""As good as with a whole transform, only the peak is wider"""
	size = 16_384
	stretch = 12_288
	tone = np.exp(2j * np.pi * 1234 / size * np.arange(160_000)).astype(np.complex64)
	result, _ = run_short_stretches(run_gpu, tone, stretch, size)
	level = 10 * np.log10(result[-1] + 1e-30)
	peak = size // 2 + 1234
	assert level.argmax() == peak
	assert level[peak] == pytest.approx(0, abs=0.001)
	assert np.delete(level, np.arange(peak - 6, peak + 7)).max() < -91.5


def test_level_and_dynamic_range(run_gpu):
	"""A full-scale tone is at 0 dB at its own frequency, and leaves the rest of the line empty"""
	size = 16_384
	frequency = 1234 / size
	tone = np.exp(2j * np.pi * frequency * np.arange(160_000)).astype(np.complex64)
	result, _ = run(run_gpu, tone, size)
	level = 10 * np.log10(result[-1] + 1e-30)
	peak = size // 2 + 1234
	assert level.argmax() == peak
	assert level[peak] == pytest.approx(0, abs=0.001)
	# The window's own sidelobes are at -92 dB close to the tone, and fall further away from it
	assert np.delete(level, np.arange(peak - 4, peak + 5)).max() < -91.5
	assert level[:size // 4].max() < -130
