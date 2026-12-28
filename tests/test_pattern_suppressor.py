# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""Compares the pattern suppressor with its reference, and checks what it leaves of patterns and signals"""
import numpy as np
import pytest

from .reference.pattern_suppressor import PERIOD, WINDOW, PatternSuppressor
from .signals import modulation

RATE = 12_000_000
WINDOW_SAMPLES = WINDOW * PERIOD


def db(value):
	return 20 * np.log10(np.abs(value) + 1e-30)


def pattern(strength=40, seed=1):
	"""Lines like the Airspy's: strong ones at multiples of 1/12 of the rate, some that are 40 dB weaker, and the rest
	far below the noise. In units of ci16, of which a step of the Airspy's converter has 8"""
	random = np.random.default_rng(seed)
	lines = 0.01 * (random.normal(size=PERIOD) + 1j * random.normal(size=PERIOD))
	lines[random.choice(PERIOD, 400, replace=False)] *= 40
	lines[::PERIOD // 12] = strength * np.exp(2j * np.pi * random.random(12)) * random.uniform(0.02, 1, 12)
	return np.fft.ifft(lines) * PERIOD


def noise(count, level=13, seed=1):
	"""As much as the Airspy has with little gain"""
	random = np.random.default_rng(seed)
	return level * (random.normal(size=count) + 1j * random.normal(size=count)) / np.sqrt(2)


def to_ci16(samples):
	return np.clip(np.rint(np.stack([samples.real, samples.imag], 1)), -32768, 32767).astype(np.int16)


def to_complex(samples):
	return samples[:, 0] + 1j * samples[:, 1]


def station(count, frequency, seed=0):
	"""A WFM station with a programme"""
	programme = np.random.default_rng(seed).normal(size=round(count / RATE * 30_000)) / 2.5
	carrier = np.exp(2j * np.pi * frequency * np.arange(count) / RATE)
	return modulation.frequency_modulate(modulation.upsample(programme, count), RATE, 75_000) * carrier


def suppress(run_dsp, samples, rate=RATE, block=WINDOW_SAMPLES, skipped=-1):
	return run_dsp("suppress_pattern", samples, np.int16, rate=rate, block=block, skipped=skipped).reshape(-1, 2)


def lines(samples):
	"""What the average period of the samples has at each of the pattern's lines"""
	samples = samples[:len(samples) // PERIOD * PERIOD]
	return np.fft.fft(to_complex(samples).reshape(-1, PERIOD).mean(0)) / PERIOD


def level_near(samples, frequency):
	"""The RMS value in the 200 kHz around it"""
	bins = np.fft.fft(samples) / len(samples)
	return np.sqrt(np.sum(np.abs(bins[np.abs(np.fft.fftfreq(len(samples), 1 / RATE) - frequency) < 1e5]) ** 2))


def check_like_reference(result, expected):
	"""The code calculates with floats, so now and then it rounds the other way"""
	assert result.shape == expected.shape
	difference = np.abs(result.astype(int) - expected)
	assert difference.max() <= 1 and difference.mean() < 1e-3


@pytest.mark.parametrize("block", [WINDOW_SAMPLES, PERIOD, 1000, 7])
def test_pattern_with_losses(run_dsp, block):
	"""Two losses that nobody reports, at any place. The strongest lines are the same after the second one."""
	count = 60 * WINDOW_SAMPLES
	samples = np.resize(pattern(), count) + noise(count)
	samples = to_ci16(np.delete(samples, np.r_[1_000_001:1_002_002, 1_900_000:1_902_400]))
	reference = PatternSuppressor(RATE)
	expected = reference.process(samples)
	assert [round(window / 1_000_000 * WINDOW_SAMPLES) for window in reference.restarts] == [1, 2]
	check_like_reference(suppress(run_dsp, samples, block=block), expected)


@pytest.mark.parametrize("per_second", [30, 60, 160])
def test_lines_are_gone_soon_after_many_losses(run_dsp, per_second):
	"""As while the dial is dragged with firmware that loses samples at each retune"""
	count = 100 * WINDOW_SAMPLES
	samples = np.resize(pattern(), count) + noise(count)
	starts = np.arange(1_000_000, 4_000_000, RATE // per_second)
	samples = to_ci16(np.delete(samples, (starts[:, None] + np.arange(2300)).ravel()))
	end = starts[-1] - 2300 * (len(starts) - 1)
	result = suppress(run_dsp, samples)
	check_like_reference(result, PatternSuppressor(RATE).process(samples))
	after = end + 4 * WINDOW_SAMPLES
	assert db(lines(samples[after:after + WINDOW_SAMPLES]) / 16384).max() > -55
	assert db(lines(result[after:after + WINDOW_SAMPLES]) / 16384).max() < -85


@pytest.mark.parametrize("milliseconds, offset", [(10, 2_000_700), (50, 700), (50, 20_000)])
def test_short_transmission_leaves_no_line(run_dsp, milliseconds, offset):
	"""It is keyed at random and close to a strong line"""
	count = 100 * WINDOW_SAMPLES
	start, length = 2_000_000, milliseconds * RATE // 1000
	keys = np.repeat(np.random.default_rng(1).random(length // 6000) > 0.5, 6000)
	samples = np.resize(pattern(), count) + noise(count)
	samples[start:start + length] += 500 * keys * np.exp(2j * np.pi * offset * np.arange(length) / RATE)
	samples = to_ci16(samples)
	reference = PatternSuppressor(RATE)
	result = suppress(run_dsp, samples)
	check_like_reference(result, reference.process(samples))
	assert not any(window * WINDOW_SAMPLES < start + length for window in reference.restarts)
	after = slice(start + length, start + length + WINDOW_SAMPLES)
	assert db(lines(samples[after]) / 16384).max() > -55
	assert db(lines(result[after]) / 16384).max() < -85


@pytest.mark.parametrize("rate", [12e6, 10e6, 6e6])
def test_pattern_disappears_and_noise_stays(run_dsp, rate):
	count = 200 * WINDOW_SAMPLES
	clean = noise(count)
	result = suppress(run_dsp, to_ci16(np.resize(pattern(), count) + clean), rate)
	kept = slice(100 * WINDOW_SAMPLES, None)
	assert db(lines(to_ci16(np.resize(pattern(), count))) / 16384).max() > -55
	left = lines(result[kept])
	assert db(left / 16384).max() < -108
	# On average, there is only what the dither of the pattern leaves
	assert 10 * np.log10(np.mean(np.abs(left / 16384) ** 2)) < -120
	power = np.mean(np.abs(to_complex(result[kept])) ** 2) / np.mean(np.abs(clean[kept]) ** 2)
	assert 10 * np.log10(power) == pytest.approx(0, abs=0.05)


def test_lines_are_gone_after_the_first_window(run_dsp):
	count = 3 * WINDOW_SAMPLES
	samples = to_ci16(np.resize(pattern(), count) + noise(count))
	result = suppress(run_dsp, samples)
	assert np.array_equal(result[:WINDOW_SAMPLES], samples[:WINDOW_SAMPLES])
	assert db(lines(samples) / 16384).max() > -55
	assert db(lines(result[WINDOW_SAMPLES:2 * WINDOW_SAMPLES]) / 16384).max() < -90


@pytest.mark.parametrize("block", [100_000, 33_333])
def test_reported_loss_keeps_the_pattern(run_dsp, block):
	count = 40 * WINDOW_SAMPLES
	samples = to_ci16(np.resize(pattern(), count) + noise(count))
	skipped = 9
	result = suppress(run_dsp, samples, block=block, skipped=skipped)
	reference = PatternSuppressor(RATE)
	expected = [reference.process(samples[:skipped * block])]
	reference.skip(block)
	expected.append(reference.process(samples[(skipped + 1) * block:]))
	assert reference.restarts == []
	check_like_reference(result, np.concatenate(expected))
	# Not even the first samples have the pattern again
	assert db(lines(result[skipped * block:][:2 * PERIOD])[::PERIOD // 12] / 16384).max() < -80


def test_samples_at_the_limit_do_not_wrap_around(run_dsp):
	"""A pattern that is far too strong, and signals that clip"""
	count = 12 * WINDOW_SAMPLES
	time = np.arange(count)
	samples = to_ci16(np.resize(pattern(3000), count) + 32_000 * np.exp(0.123j * time) + noise(count, 3000))
	assert (np.abs(samples.astype(int)) >= 32767).mean() > 0.01
	expected = PatternSuppressor(RATE).process(samples)
	assert (np.abs(expected.astype(int)) >= 32767).mean() > 0.01
	result = suppress(run_dsp, samples)
	check_like_reference(result, expected)


@pytest.mark.parametrize("distance, lowest, highest",
	[(0, -200, -40), (0.1, -13, -9), (0.3, -1.5, -0.5), (1, -0.1, 0.1)])
def test_carrier_beside_a_line(run_dsp, distance, lowest, highest):
	"""distance is in Hz, and the other two in dB"""
	rate = 3e6 # a low one makes the test shorter
	time = np.arange(int(3 * rate)) / rate
	wave = np.exp(2j * np.pi * (100 * rate / PERIOD + distance) * time)
	result = to_complex(suppress(run_dsp, to_ci16(30 * wave + noise(len(wave))), rate))
	kept = slice(int(2 * rate), None)
	assert lowest < db(np.mean(result[kept] * wave[kept].conj()) / 30) < highest


def test_strong_carrier_on_a_line_stays(run_dsp):
	count = 40 * WINDOW_SAMPLES
	carrier = np.exp(2j * np.pi * 100 / PERIOD * np.arange(count))
	result = to_complex(suppress(run_dsp, to_ci16(100 * carrier + noise(count))))
	assert db(np.mean(result * carrier.conj()) / 100) == pytest.approx(0, abs=0.01)


def test_stations_stay_as_they_are(run_dsp):
	"""They are on three of the pattern's lines, and there is no pattern at all"""
	count = 40 * WINDOW_SAMPLES
	samples = noise(count) + sum(1300 * station(count, 2e6 * i, i + 1) for i in (-1, 0, 1))
	samples = to_ci16(samples)
	change = to_complex(suppress(run_dsp, samples)) - to_complex(samples)
	assert db(np.std(change) / np.std(to_complex(samples))) < -65


def test_lines_are_gone_also_under_a_station(run_dsp):
	"""They are known when it begins, or it is there from the start"""
	count = 260 * WINDOW_SAMPLES
	begin = 50 * WINDOW_SAMPLES
	strong = 300 * station(count, 1e6)
	strong[:begin] = 0
	clean = noise(count) + strong + 30 * station(count, -1e6)
	result = to_complex(suppress(run_dsp, to_ci16(np.resize(pattern(), count) + clean)))
	kept = slice(200 * WINDOW_SAMPLES, None)
	for place in (PERIOD // 12, -PERIOD // 12):
		before = np.fft.fft(pattern())[place] / PERIOD
		left = np.fft.fft((result - clean)[kept].reshape(-1, PERIOD).mean(0))[place] / PERIOD
		assert db(before / 16384) > -70
		assert db(left / before) < -20


def test_weak_carriers_beside_lines_do_not_disturb_a_station(run_dsp):
	"""They are too close to strong lines to be told from these at first, and turn slowly against them"""
	count = 100 * WINDOW_SAMPLES
	time = np.arange(count) / RATE
	carriers = sum(1.5 * np.exp(2j * np.pi * (place + 10) * time) for place in (1e6, -3e6, 4e6, -1e6))
	strong = 300 * station(count, 610e3)
	clean = noise(count, 1) + carriers + strong
	result = to_complex(suppress(run_dsp, to_ci16(np.resize(pattern(), count) + clean)))
	kept = slice(30 * WINDOW_SAMPLES, None)
	assert db(level_near((result - clean)[kept], 610e3) / 300) < -45 # what the pattern has under the station


def test_drift_does_not_begin_afresh(run_dsp):
	"""With hardly any noise, even a small change of the pattern is far above it"""
	count = 100 * WINDOW_SAMPLES
	clean = noise(count, 1)
	drift = np.linspace(1, 1.01, count) # more than the Airspy's in 0.4 s
	samples = to_ci16(np.resize(pattern(), count) * drift + clean)
	reference = PatternSuppressor(RATE)
	result = suppress(run_dsp, samples)
	check_like_reference(result, reference.process(samples))
	assert reference.restarts == []
	assert db(lines(result[-10 * WINDOW_SAMPLES:]) / 16384).max() < -90


def test_stations_leave_nothing_behind(run_dsp):
	"""As when the receiver is tuned"""
	count = 100 * WINDOW_SAMPLES
	begin = 70 * WINDOW_SAMPLES + 1000
	samples = np.resize(pattern(), count) + noise(count)
	samples[:begin] += 1300 * station(begin, 1.3e6)
	samples[begin:] += 1300 * station(count - begin, -1.3e6)
	samples = to_ci16(samples)
	result = suppress(run_dsp, samples)
	change = to_complex(result.astype(float) - samples)[begin:begin + 10 * WINDOW_SAMPLES]
	place = np.fft.fftfreq(PERIOD, 1 / RATE)
	assert db(lines(np.stack([change.real, change.imag], 1))[np.abs(place - 1.3e6) < 1e5] / 16384).max() < -85


def test_data_after_a_tone_on_a_line(run_dsp):
	"""A transmitter that idles on a line, which looks like one of the pattern. The data after it stay as they are."""
	count = 100 * WINDOW_SAMPLES
	begin = 60 * WINDOW_SAMPLES
	bits = np.repeat(np.random.default_rng(1).choice([-1, 1], count // 1250 + 1), 1250)[:count] # 9600 Bd
	bits[:begin] = 0
	signal = 15 * np.exp(2j * np.pi * (100 / PERIOD * np.arange(count) + np.cumsum(bits * 2400 / RATE)))
	samples = to_ci16(signal + noise(count))
	change = to_complex(suppress(run_dsp, samples).astype(float) - samples)
	power = lambda place: 10 * np.log10(np.mean(np.abs(change[place]) ** 2) / 15 ** 2 + 1e-9)
	assert power(slice(begin - 10 * WINDOW_SAMPLES, begin)) > -1
	assert power(slice(begin + 3 * WINDOW_SAMPLES, None)) < -30
