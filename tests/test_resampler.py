# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""Compares the resampler with its reference, and checks what it promises"""
import numpy as np
import pytest

from .reference import resampler

# Input rate, output rate, passband
RATIOS = [(48_000, 48_000, 20_000), (50_000, 48_000, 20_000), (312_500, 240_000, 100_000), (12_500, 48_000, 5000),
	(781_250, 48_000, 16_000)]
BLOCKS = [100_000, 1000, 7]


def noise(count, seed=1):
	random = np.random.default_rng(seed)
	return (random.normal(size=count) + 1j * random.normal(size=count)).astype(np.complex64)


def tone(frequency, rate, count):
	return np.exp(2j * np.pi * frequency / rate * np.arange(count)).astype(np.complex64)


def run(run_dsp, samples, ratio, block=1000, correction=1):
	input_rate, output_rate, passband = ratio
	return run_dsp("resample", samples, np.complex64, input_rate=input_rate, output_rate=output_rate,
		passband=passband, correction=correction, block=block)


def compare(samples, expected_tone, skip=400):
	"""The level of the tone in dB, and the highest level of everything else"""
	samples, expected_tone = samples[skip:], expected_tone[skip:]
	amplitude = np.mean(samples * expected_tone.conj())
	rest = np.abs(samples - amplitude * expected_tone).max()
	return 20 * np.log10(np.abs(amplitude)), 20 * np.log10(rest + 1e-30)


@pytest.mark.parametrize("block", BLOCKS)
@pytest.mark.parametrize("correction", [1, 1.005, 0.9999])
@pytest.mark.parametrize("ratio", RATIOS, ids=str)
def test_resampler(run_dsp, ratio, correction, block):
	samples = noise(20_000)
	result = run(run_dsp, samples, ratio, block, correction)
	expected = resampler.resample(samples, *ratio, correction)
	# One more or less, where the last one falls exactly on the end
	assert abs(len(result) - len(expected)) <= 1
	count = min(len(result), len(expected))
	assert np.abs(result[:count] - expected[:count]).max() < 1e-4 * np.abs(expected).max()


@pytest.mark.parametrize("ratio", RATIOS, ids=str)
def test_passband_is_kept_and_the_rest_suppressed(run_dsp, ratio):
	input_rate, output_rate, passband = ratio
	for frequency in (0, 0.1 * passband, -0.5 * passband, 0.99 * passband):
		result = run(run_dsp, tone(frequency, input_rate, 60_000), ratio)
		level, rest = compare(result, tone(frequency, output_rate, len(result)))
		assert level == pytest.approx(0, abs=0.01)
		assert rest < -80

	# Would be folded onto the passband
	for frequency in (output_rate - 0.99 * passband, -output_rate, input_rate / 2 - 100):
		if output_rate - passband < abs(frequency) < input_rate / 2:
			result = run(run_dsp, tone(frequency, input_rate, 60_000), ratio)
			assert 20 * np.log10(np.abs(result[400:]).max()) < -80


def test_ratio_is_exact_in_the_long_run(run_dsp):
	for ratio in RATIOS:
		result = run(run_dsp, np.zeros(1_000_000, np.complex64), ratio, 10_000)
		assert abs(len(result) - 1_000_000 * ratio[1] / ratio[0]) <= 1


def test_stereo_channels_stay_apart(run_dsp):
	"""Audio has the left channel in the real part and the right one in the imaginary part"""
	left = np.sin(2 * np.pi * 1000 / 48_000 * np.arange(20_000)).astype(np.complex64)
	result = run(run_dsp, left, RATIOS[0], correction=1.001)
	assert np.abs(result.imag).max() == 0
