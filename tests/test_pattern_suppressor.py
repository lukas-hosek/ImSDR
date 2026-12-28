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
	"""The code calculates with floats, so now and then it rounds the other way. And a line that is just clear enough
	may be subtracted by only one of them for a window."""
	assert result.shape == expected.shape
	difference = np.abs(result.astype(int) - expected)
	windows = difference[:len(difference) // WINDOW_SAMPLES * WINDOW_SAMPLES].reshape(-1, 2 * WINDOW_SAMPLES).mean(1)
	assert difference.max() <= 1 and (windows < 2e-3).mean() > 0.9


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


@pytest.mark.parametrize("per_second", [30, 60])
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


def test_loss_is_noticed_by_two_strong_lines(run_dsp):
	"""As many as the Airspy has beside 0 Hz at 12 MS/s"""
	count = 60 * WINDOW_SAMPLES
	time = np.arange(count)
	samples = 8 * (np.exp(2j * np.pi * time / 6) + np.exp(-2j * np.pi * time / 6)) + noise(count)
	at = 40 * WINDOW_SAMPLES + 1000
	samples = to_ci16(np.delete(samples, np.r_[at:at + 1004]))
	reference = PatternSuppressor(RATE)
	result = suppress(run_dsp, samples)
	check_like_reference(result, reference.process(samples))
	assert len(reference.restarts) == 1 and 41 <= reference.restarts[0] <= 44
	assert db(lines(result[45 * WINDOW_SAMPLES:]) / 16384).max() < -90


def test_loss_is_noticed_by_many_weak_lines(run_dsp):
	"""Each of them alone tells hardly anything about a window"""
	count = 200 * WINDOW_SAMPLES
	random = np.random.default_rng(1)
	spectrum = np.zeros(PERIOD, complex)
	spectrum[random.choice(PERIOD, 1000, replace=False)] = 0.05 * np.exp(2j * np.pi * random.random(1000))
	samples = np.resize(np.fft.ifft(spectrum) * PERIOD, count) + noise(count)
	at = 180 * WINDOW_SAMPLES + 1000
	samples = to_ci16(np.delete(samples, np.r_[at:at + 1003]))
	reference = PatternSuppressor(RATE)
	check_like_reference(suppress(run_dsp, samples), reference.process(samples))
	assert len(reference.restarts) == 1 and 181 <= reference.restarts[0] <= 183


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
def test_carrier_beside_a_strong_line(run_dsp, distance, lowest, highest):
	"""distance is in Hz, and the other two in dB"""
	rate = 6e6
	time = np.arange(int(2.5 * rate)) / rate
	wave = np.exp(2j * np.pi * (rate / 12 + distance) * time)
	result = to_complex(suppress(run_dsp, to_ci16(30 * wave + noise(len(wave))), rate))
	kept = slice(int(1.5 * rate), None)
	assert lowest < db(np.mean(result[kept] * wave[kept].conj()) / 30) < highest


@pytest.mark.parametrize("line, strength", [(512, 60), (100, 7)])
def test_carrier_above_the_lines_of_the_airspy_stays(run_dsp, line, strength):
	"""Even if it is exactly on a line"""
	count = 40 * WINDOW_SAMPLES
	carrier = np.exp(2j * np.pi * line / PERIOD * np.arange(count))
	result = to_complex(suppress(run_dsp, to_ci16(strength * carrier + noise(count))))
	assert db(np.mean(result * carrier.conj()) / strength) == pytest.approx(0, abs=0.05)


def test_dc_offset_disappears(run_dsp):
	"""That of the Airspy's converter is at the edge of the spectrum, and has no limit"""
	count = 10 * WINDOW_SAMPLES
	samples = to_ci16(300 * (-1.0) ** np.arange(count) + noise(count))
	result = suppress(run_dsp, samples)[WINDOW_SAMPLES:]
	assert db(lines(result) / 16384).max() < -90


@pytest.mark.parametrize("distance", [6, 20, 40])
def test_strong_carrier_beside_a_line_does_not_disturb_its_neighbours(run_dsp, distance):
	"""distance is in Hz"""
	count = 200 * WINDOW_SAMPLES
	frequency = 700 * RATE / PERIOD + distance
	clean = 3000 * np.exp(2j * np.pi * frequency / RATE * np.arange(count)) + noise(count)
	samples = to_ci16(np.resize(pattern(), count) + clean)
	reference = PatternSuppressor(RATE)
	expected = reference.process(samples)
	assert reference.restarts == []
	result = suppress(run_dsp, samples)
	check_like_reference(result, expected)
	kept = slice(10 * WINDOW_SAMPLES, None)
	assert level_near((to_complex(result) - clean)[kept], frequency) < 0.2 * level_near(noise(count)[kept], frequency)


def test_many_weak_carriers_do_not_begin_it_afresh_for_ever(run_dsp):
	"""Those beside a line move slowly against it, as all lines do when samples got lost. Shortwave has as many."""
	count = 200 * WINDOW_SAMPLES
	random = np.random.default_rng(1)
	spectrum = np.zeros(count, complex)
	places = random.integers(-count * 5 // 12, count * 5 // 12, 300)
	spectrum[places] = 10 ** random.uniform(-1, 0.8, 300) * np.exp(2j * np.pi * random.random(300))
	samples = to_ci16(np.resize(pattern(), count) + np.fft.ifft(spectrum) * count + noise(count))
	reference = PatternSuppressor(RATE)
	check_like_reference(suppress(run_dsp, samples), reference.process(samples))
	assert len(reference.restarts) <= 6


def test_tones_that_end_are_no_loss(run_dsp):
	"""They were on strong lines, and each looked like one"""
	count = 130 * WINDOW_SAMPLES
	time = np.arange(count)
	samples = noise(count)
	for line, end in ((1, 40), (2, 70), (3, 100)):
		samples += 20 * np.exp(2j * np.pi * line * time / 12) * (time < end * WINDOW_SAMPLES + 1000)
	samples = to_ci16(samples)
	reference = PatternSuppressor(RATE)
	result = suppress(run_dsp, samples)
	check_like_reference(result, reference.process(samples))
	assert reference.restarts == []
	assert db(lines(result[104 * WINDOW_SAMPLES:]) / 16384).max() < -90


@pytest.mark.parametrize("distance", [0.5, 1.5])
def test_carrier_that_falls_silent_beside_a_line_stays(run_dsp, distance):
	"""As that of a station does. Its modulation has kept it apart from the line, which is known."""
	count = 200 * WINDOW_SAMPLES
	begin, end = 100 * WINDOW_SAMPLES, 150 * WINDOW_SAMPLES
	voice = modulation.upsample(np.random.default_rng(1).normal(size=round(count / RATE * 30_000)) / 2.5, count)
	voice[begin:end] = 0
	carrier = np.exp(2j * np.pi * np.arange(count) * (1 / 6 + distance / RATE))
	clean = 30 * modulation.frequency_modulate(voice, RATE, 75_000) * carrier + noise(count)
	result = to_complex(suppress(run_dsp, to_ci16(np.resize(pattern(), count) + clean)))
	pause = slice(begin + 5 * WINDOW_SAMPLES, end)
	assert db(np.abs(np.mean((result - clean)[pause] * carrier[pause].conj())) / 30) < -20


@pytest.mark.parametrize("baud, strength", [(1200, 16), (2400, 50), (2400, 9), (4800, 9)])
def test_line_stays_away_under_a_narrow_signal(run_dsp, baud, strength):
	"""It is known when the signal begins, which is on hardly more lines than this one"""
	count = 300 * WINDOW_SAMPLES
	begin = 50 * WINDOW_SAMPLES
	symbols = np.random.default_rng(1).choice([1, 1j, -1, -1j], round(count / RATE * baud))
	place = PERIOD // 6
	signal = modulation.upsample(symbols, count) * np.exp(2j * np.pi * place / PERIOD * np.arange(count))
	signal[:begin] = 0
	clean = strength * signal + noise(count)
	result = to_complex(suppress(run_dsp, to_ci16(np.resize(pattern(), count) + clean)))
	left = np.fft.fft((result - clean)[2 * begin:].reshape(-1, PERIOD).mean(0))[place] / PERIOD
	assert db(left / (np.fft.fft(pattern())[place] / PERIOD)) < -20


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


def test_weak_pattern_leaves_no_lines_by_rounding(run_dsp):
	"""It has only four different values, all of them between whole numbers"""
	count = 150 * WINDOW_SAMPLES
	period = np.array([0.4 + 0.3j, -0.45 + 0.2j, 0.4 - 0.35j, -0.3 - 0.3j])
	result = suppress(run_dsp, to_ci16(np.resize(period, count) + noise(count)))
	assert db(lines(result[50 * WINDOW_SAMPLES:]) / 16384).max() < -108


@pytest.mark.parametrize("strength, highest", [(300, -6), (1300, -4.5)])
def test_drift_is_followed_under_a_station(run_dsp, strength, highest):
	"""By a quarter of a turn. The rate only sets how fast the pattern is forgotten, so a low one makes the test
	short."""
	count = 400 * WINDOW_SAMPLES
	time = np.arange(count)
	drift = np.maximum(time / count - 0.25, 0) / 4
	line = 40 * np.exp(2j * np.pi * (time / 6 + drift))
	clean = noise(count) + strength * station(count, RATE / 6)
	left = to_complex(suppress(run_dsp, to_ci16(clean + line), 600e3)) - clean
	kept = slice(300 * WINDOW_SAMPLES, None)
	parts = (left[kept] * line[kept].conj()).reshape(-1, 10 * WINDOW_SAMPLES).mean(1) / 40 ** 2
	assert db(np.abs(parts).mean()) < highest


def test_window_of_zeros_does_not_end_the_learning(run_dsp):
	"""They are all the same, but don't tell more about the pattern than others"""
	count = 80 * WINDOW_SAMPLES
	samples = to_ci16(np.resize(pattern(), count) + noise(count))
	samples[20 * WINDOW_SAMPLES:21 * WINDOW_SAMPLES] = 0
	result = suppress(run_dsp, samples)
	check_like_reference(result, PatternSuppressor(RATE).process(samples))
	assert db(lines(result[-10 * WINDOW_SAMPLES:]) / 16384).max() < -78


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


def test_data_after_a_tone_on_a_strong_line(run_dsp):
	"""A transmitter that idles on a line, which looks like one of the pattern. The data after it stay as they are."""
	count = 100 * WINDOW_SAMPLES
	begin = 60 * WINDOW_SAMPLES
	bits = np.repeat(np.random.default_rng(1).choice([-1, 1], count // 1250 + 1), 1250)[:count] # 9600 Bd
	bits[:begin] = 0
	signal = 15 * np.exp(2j * np.pi * (np.arange(count) / 12 + np.cumsum(bits * 2400 / RATE)))
	samples = to_ci16(signal + noise(count))
	change = to_complex(suppress(run_dsp, samples).astype(float) - samples)
	power = lambda place: 10 * np.log10(np.mean(np.abs(change[place]) ** 2) / 15 ** 2 + 1e-9)
	assert power(slice(begin - 10 * WINDOW_SAMPLES, begin)) > -1
	assert power(slice(begin + 3 * WINDOW_SAMPLES, None)) < -30
