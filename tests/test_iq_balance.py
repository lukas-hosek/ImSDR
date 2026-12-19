# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""Compares the IQ balancer with its reference, and checks what it leaves of the images in many kinds of bands"""
import numpy as np
import pytest

from .reference import iq_balance
from .signals import modulation
from .signals.imbalance import Imbalance

RATE = 2_400_000
IMBALANCES = {
	# Like the HackRF's, as measured
	"small": Imbalance(0.02, 0.1, 0.1e-9),
	"large": Imbalance(0.3, 1.5),
}


def db(value):
	return 20 * np.log10(np.abs(value) + 1e-30)


def noise(count, level, seed=1):
	random = np.random.default_rng(seed)
	return level * (random.normal(size=count) + 1j * random.normal(size=count)) / np.sqrt(2)


def shifted(signal, frequency, sample_rate):
	return signal * np.exp(2j * np.pi * frequency * np.arange(len(signal)) / sample_rate)


def fm_station(count, frequency, level, sample_rate=RATE, seed=1):
	"""Noise as its programme, so that no two stations are alike"""
	programme = np.random.default_rng(seed).normal(size=round(count / sample_rate * 30_000)) / 2.5
	signal = modulation.frequency_modulate(modulation.upsample(programme, count), sample_rate, 75_000)
	return level * shifted(signal, frequency, sample_rate)


def am_station(count, frequency, level):
	audio = modulation.tone(1000, count / RATE, RATE, 0.5)
	return level * shifted(1 + audio, frequency, RATE)


def received(signal, imbalance, sample_rate=RATE):
	"""With the noise and the 8 bits of a HackRF"""
	samples = imbalance.apply(signal + noise(len(signal), 0.008, seed=99), sample_rate)
	return (np.round(samples.real * 128) + 1j * np.round(samples.imag * 128)).astype(np.complex64) / 128


def estimate(run_dsp, samples, sample_rate=RATE):
	"""The offset and the slope, after all samples"""
	lines = run_dsp("estimate_imbalance", samples, np.complex128, rate=sample_rate, block=100_000)
	return lines.reshape(-1, 2)[-1]


def remaining_image(line, imbalance, frequency, sample_rate=RATE):
	"""In dB, relative to its signal, with the correction's own errors. frequency is that of the signal."""
	part = -np.atleast_1d(frequency) / (sample_rate / 2)
	return db(imbalance.line(-np.atleast_1d(frequency)) - line[0] - line[1] * iq_balance.ramp_response(part))


# Each station's frequency and level
FOUR_STATIONS = ((-700e3, 0.2), (-300e3, 0.05), (200e3, 0.1), (900e3, 0.03))
BANDS = {
	"four stations": FOUR_STATIONS,
	"one station": ((300e3, 0.3),),
	"one weak station": ((300e3, 0.03),),
	"a station at the centre, and another": ((0, 0.3), (600e3, 0.05)),
}
MIRRORED_BANDS = {
	"equally strong": ((400e3, 0.2), (-400e3, 0.2)),
	"10 dB apart": ((400e3, 0.2), (-400e3, 0.06)),
}


def fm_band(stations, seconds, sample_rate=RATE):
	count = round(seconds * sample_rate)
	return sum(fm_station(count, frequency, level, sample_rate, seed)
		for seed, (frequency, level) in enumerate(stations))


def frequencies(stations):
	"""Without one at the centre, which is its own image"""
	return np.array([frequency for frequency, _ in stations if frequency != 0])


@pytest.mark.parametrize("block", [131_072, 1001, 99])
@pytest.mark.parametrize("sample_rate", [250_000, 4_000_000])
def test_balancer_is_like_the_reference(run_dsp, sample_rate, block):
	"""Long enough for two estimates, at a rate where every sample counts and at one where some are left out"""
	seconds = 420 * max(iq_balance.SIZE / sample_rate, 1 / iq_balance.TRANSFORMS_PER_SECOND)
	stations = ((-0.3 * sample_rate, 0.2), (0.2 * sample_rate, 0.05))
	samples = received(fm_band(stations, seconds, sample_rate), Imbalance(0.3, 1.5, 0.002 / sample_rate), sample_rate)
	result = run_dsp("balance", samples, np.complex64, rate=sample_rate, block=block)
	expected = iq_balance.balance(samples.astype(complex), sample_rate, block)
	# The correction itself is about 2 % of the samples
	assert np.abs(expected - samples).max() > 0.003
	assert np.abs(result - expected).max() < 1e-6


def test_filter_of_the_balancer_follows_the_frequency():
	part = np.linspace(0, 0.9, 500)
	error = np.abs(iq_balance.ramp_response(part) - part)
	assert error[part <= 0.75].max() < 0.04
	assert error.max() < 0.17


@pytest.mark.parametrize("imbalance", IMBALANCES.values(), ids=IMBALANCES)
@pytest.mark.parametrize("stations", BANDS.values(), ids=BANDS)
def test_images_are_gone_after_a_second(run_dsp, stations, imbalance):
	line = estimate(run_dsp, received(fm_band(stations, 1), imbalance))
	assert db(imbalance.line(0)) > -58
	assert remaining_image(line, imbalance, frequencies(stations)).max() < -62


@pytest.mark.parametrize("delay", [1e-9, 20e-9])
def test_difference_in_delay_is_found(run_dsp, delay):
	"""The image is stronger the further it is from the centre, so one value for the whole band isn't enough"""
	imbalance = Imbalance(0.3, 1.5, delay)
	line = estimate(run_dsp, received(fm_band(FOUR_STATIONS, 1), imbalance))
	# At the upper edge of the band, the image is pi * delay * frequency strong
	assert line[1] == pytest.approx(1j * np.pi * delay * RATE / 2, abs=3e-4)
	assert np.abs(line - [imbalance.line(0), line[1]]).max() < 3e-4


@pytest.mark.parametrize("stations", MIRRORED_BANDS.values(), ids=MIRRORED_BANDS)
def test_stations_that_mirror_each_other_take_longer(run_dsp, stations):
	"""They say little about the imbalance, which the balancer mustn't make worse"""
	imbalance = IMBALANCES["small"]
	samples = received(fm_band(stations, 8), imbalance)
	uncorrected = db(imbalance.line(frequencies(stations))).max()
	assert remaining_image(estimate(run_dsp, samples[:RATE]), imbalance, frequencies(stations)).max() < -48
	assert remaining_image(estimate(run_dsp, samples), imbalance, frequencies(stations)).max() < uncorrected


@pytest.mark.parametrize("frequency", [0, 200, 5000])
def test_carrier_at_the_centre_is_no_imbalance(run_dsp, frequency):
	samples = received(am_station(RATE, frequency, 0.3), IMBALANCES["small"])
	assert np.array_equal(estimate(run_dsp, samples), [0, 0])


def test_carrier_near_the_centre_is_corrected(run_dsp):
	imbalance = IMBALANCES["small"]
	line = estimate(run_dsp, received(am_station(RATE, 12_000, 0.3), imbalance))
	assert remaining_image(line, imbalance, [12_000, 1e6, -1e6]).max() < -70


def test_estimate_stays_while_there_is_only_noise(run_dsp):
	silence = noise(RATE, 0.05).astype(np.complex64)
	assert np.array_equal(estimate(run_dsp, silence), [0, 0])
	# Until the averages have forgotten the station, its estimate still changes a little
	imbalance = IMBALANCES["large"]
	station = received(fm_band(((300e3, 0.3),), 1), imbalance)
	line = estimate(run_dsp, np.concatenate([station, *[silence] * 12]))
	assert remaining_image(line, imbalance, 300e3).max() < -50


def test_silence_changes_nothing(run_dsp):
	"""Not a single number may be broken, as that would stay in the averages forever"""
	silence = np.zeros(RATE, np.complex64)
	assert np.array_equal(run_dsp("balance", silence, np.complex64, rate=RATE, block=100_000), silence)
	imbalance = IMBALANCES["large"]
	station = received(fm_band(((300e3, 0.3),), 1), imbalance)
	line = estimate(run_dsp, np.concatenate([silence, station, station]))
	assert remaining_image(line, imbalance, 300e3).max() < -60


def test_image_sinks_in_the_samples(run_dsp):
	"""Not only the estimate, but the result: the tone's power at the mirrored frequency"""
	imbalance = IMBALANCES["large"]
	time = np.arange(RATE) / RATE
	samples = received(fm_band(FOUR_STATIONS, 1) + 0.1 * np.exp(2j * np.pi * 500e3 * time), imbalance)
	result = run_dsp("balance", samples, np.complex64, rate=RATE, block=100_000)
	window = np.hanning(RATE // 2)

	def image(signal):
		last_half = signal[RATE // 2:] * window
		tone, mirrored = (np.vdot(np.exp(2j * np.pi * f * time[RATE // 2:]), last_half) for f in (500e3, -500e3))
		return db(mirrored / tone)
	assert image(samples) == pytest.approx(-33.3, abs=0.2)
	assert image(result) < -60
