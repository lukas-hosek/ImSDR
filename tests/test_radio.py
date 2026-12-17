# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""Compares the parts of a radio with their references, and checks what the whole radio promises"""
import numpy as np
import pytest

from .reference import radio
from .signals import band, modulation, sigmf

BLOCKS = [100_000, 1000, 7]
AUDIO_RATE = 48_000
CHANNEL_RATE = 384_000


def noise(count, seed=1):
	random = np.random.default_rng(seed)
	return (random.normal(size=count) + 1j * random.normal(size=count)).astype(np.complex64)


def tone(frequency, rate, count):
	return np.exp(2j * np.pi * (frequency * np.arange(count) / rate % 1)).astype(np.complex64)


def db(amplitude):
	return 20 * np.log10(np.abs(amplitude) + 1e-30)


@pytest.mark.parametrize("block", BLOCKS)
@pytest.mark.parametrize("shift", [0, 123_456.7, -1e6, 9_999_999.9, 1e-9])
def test_frequency_shift(run_dsp, shift, block):
	samples = noise(20_000)
	result = run_dsp("shift", samples, np.complex64, rate=20e6, shift=shift, second_shift=shift, block=block)
	assert np.abs(result - radio.shift(samples, 20e6, shift)).max() < 2e-6


def test_frequency_shift_stays_exact(run_dsp):
	"""Ten seconds at 2 MS/s: an error of the frequency or the phase would add up"""
	ones = np.ones(20_000_000, np.complex64)
	result = run_dsp("shift", ones, np.complex64, rate=2e6, shift=-712_345.678, second_shift=-712_345.678,
		block=131_072)
	end = slice(len(ones) - 1000, None)
	assert np.abs(result[end] - radio.shift(ones, 2e6, -712_345.678)[end]).max() < 1e-6
	assert np.abs(np.abs(result) - 1).max() < 1e-6


def test_frequency_shift_changes_without_a_jump(run_dsp):
	result = run_dsp("shift", np.ones(2000, np.complex64), np.complex64, rate=1e6, shift=10_000, second_shift=-30_000,
		block=1001)
	steps = np.angle(result[1:] / result[:-1]) * 1e6 / (2 * np.pi)
	# The last of these leads over the change
	assert np.allclose(steps[:1001], 10_000, atol=1)
	assert np.allclose(steps[1001:], -30_000, atol=1)


# Input rate, output rate, passband. The third band is too wide for its input.
CONVERSIONS = [(2e6, 384e3, 140e3), (20e6, 384e3, 140e3), (250e3, 384e3, 140e3), (12.5e6 / 16, 48e3, 20e3),
	(20e6, 48e3, 20e3)]


@pytest.mark.parametrize("block", BLOCKS)
@pytest.mark.parametrize("conversion", CONVERSIONS, ids=str)
def test_down_converter(run_dsp, conversion, block):
	input_rate, output_rate, passband = conversion
	samples = noise(100_000)
	center = 0.1 * input_rate
	result = run_dsp("down_convert", samples, np.complex64, input_rate=input_rate, output_rate=output_rate,
		passband=passband, center=center, block=block)
	expected = radio.down_convert(samples, *conversion, center)
	assert abs(len(result) - len(expected)) <= 1
	count = min(len(result), len(expected))
	assert np.abs(result[:count] - expected[:count]).max() < 1e-4 * np.abs(expected).max()


@pytest.mark.parametrize("conversion", CONVERSIONS, ids=str)
def test_down_converter_keeps_its_band_and_nothing_else(run_dsp, conversion):
	input_rate, output_rate, passband = conversion
	passband = min(passband, 0.45 * input_rate)
	center = -0.13 * input_rate

	def level(offset):
		"""Of what is left of a tone at this distance from the centre"""
		samples = tone(center + offset, input_rate, round(input_rate * 0.02))
		result = run_dsp("down_convert", samples, np.complex64, input_rate=input_rate, output_rate=output_rate,
			passband=conversion[2], center=center, block=100_000)[200:]
		time = np.arange(len(result)) / output_rate
		amplitude = np.mean(result * np.exp(-2j * np.pi * offset * time))
		return db(amplitude), db(np.abs(result - amplitude * np.exp(2j * np.pi * offset * time)).max())

	for share in (0, 0.5, -0.99, 0.99):
		wanted, rest = level(share * passband)
		assert wanted == pytest.approx(0, abs=0.01)
		assert rest < -78
	# Would be folded onto the passband
	for distance in (output_rate - 0.99 * passband, -output_rate, 2.1 * output_rate, 0.49 * input_rate):
		if output_rate - passband < abs(distance) < input_rate / 2:
			assert max(level(distance)) < -78


BANDS = [(CHANNEL_RATE, 30_000, -100_000, 100_000), (48_000, 300, 300, 2700), (48_000, 300, -2700, -300),
	(48_000, 1000, -12_500, 12_500)]


@pytest.mark.parametrize("block", BLOCKS)
@pytest.mark.parametrize("edges", BANDS, ids=str)
def test_band_filter(run_dsp, edges, block):
	samples = noise(10_000)
	rate, transition, low, high = edges
	result = run_dsp("band_filter", samples, np.complex64, rate=rate, transition=transition, low=low, high=high,
		block=block)
	assert np.abs(result - radio.filter_band(samples, *edges)).max() < 1e-5


@pytest.mark.parametrize("edges", BANDS, ids=str)
def test_band_filter_keeps_only_its_band(run_dsp, edges):
	rate, transition, low, high = edges

	def level(frequency):
		result = run_dsp("band_filter", tone(frequency, rate, 5000), np.complex64, rate=rate, transition=transition,
			low=low, high=high, block=5000)
		return db(np.abs(result[-1000:]).max())

	half = transition / 2
	for frequency in (low + half, (low + high) / 2, high - half):
		assert level(frequency) == pytest.approx(0, abs=0.01)
	for frequency in (low, high):
		assert level(frequency) == pytest.approx(-6.02, abs=0.1)
	for frequency in (low - half, high + half, low - 2 * transition, high + 3 * transition):
		assert level(frequency) < -80


@pytest.mark.parametrize("block", BLOCKS)
def test_fm_demodulator(run_dsp, block):
	samples = noise(20_000)
	samples[5000:5010] = 0
	result = run_dsp("demodulate_fm", samples, np.float32, rate=CHANNEL_RATE, deviation=75_000, block=block)
	expected = radio.demodulate_fm(samples, CHANNEL_RATE, 75_000)
	assert np.abs(result - expected).max() < 2e-6
	assert np.all(result[5000:5011] == 0)


@pytest.mark.parametrize("time_constant", [0, 50e-6, 75e-6, 750e-6])
def test_de_emphasis(run_dsp, time_constant):
	samples = noise(5000)
	result = run_dsp("de_emphasis", samples, np.complex64, rate=AUDIO_RATE, time=time_constant, block=77)
	assert np.abs(result - radio.de_emphasis(samples, AUDIO_RATE, time_constant)).max() < 1e-5


@pytest.mark.parametrize("time_constant", [50e-6, 75e-6, 750e-6])
def test_de_emphasis_is_like_the_analog_network(run_dsp, time_constant):
	impulse = np.zeros(AUDIO_RATE, np.complex64)
	impulse[0] = 1
	result = run_dsp("de_emphasis", impulse, np.complex64, rate=AUDIO_RATE, time=time_constant, block=len(impulse))
	frequency = np.arange(0, 15_001, 100)
	gain = np.abs(np.fft.fft(result))[frequency]
	assert np.abs(db(gain / radio.de_emphasis_gain(frequency, time_constant))).max() < 0.1


def receive(run_dsp, samples, rate, offset, filter=200_000, de_emphasis=50, block=16_000):
	"""The audio, as two columns"""
	return run_dsp("receive", samples.astype(np.complex64), np.float32, rate=rate, offset=offset, filter=filter,
		de_emphasis=de_emphasis, block=block).reshape(-1, 2)


def split_tone(audio, frequency):
	"""The complex amplitude of a tone, and everything else. A whole number of tenths of a second, so that the tones fit
	into them"""
	length = len(audio) // 4800 * 4800
	audio = audio[-length:]
	wave = np.exp(-2j * np.pi * frequency * np.arange(length) / AUDIO_RATE)
	amplitude = 2 * np.mean(audio * wave)
	return amplitude, audio - np.real(amplitude * wave.conj())


def measure_tone(audio, frequency):
	"""The amplitude of a tone, and the RMS of everything else"""
	amplitude, rest = split_tone(audio, frequency)
	return np.abs(amplitude), np.sqrt(np.mean(rest ** 2))


def wfm_tone(frequency, rate, seconds=1, amplitude=0.9, offset=0):
	signal = modulation.frequency_modulate(modulation.tone(frequency, seconds, rate, amplitude), rate, 75_000)
	return signal * np.exp(2j * np.pi * (offset * np.arange(len(signal)) / rate % 1))


RATES = [2_000_000, 20_000_000, 12_500_000 / 16, 250_000]


@pytest.mark.parametrize("rate", RATES, ids=str)
def test_wfm_has_no_distortion(run_dsp, rate):
	"""A loud tone without any noise: everything else in the audio is the receiver's fault"""
	offset = 0.2 * rate if rate > 1e6 else 0
	for frequency in (50, 1000, 5000, 14_900):
		signal = wfm_tone(frequency, rate, offset=offset)
		audio = receive(run_dsp, signal, rate, offset, de_emphasis=0)[4800:]
		assert np.array_equal(audio[:, 0], audio[:, 1])
		level, rest = measure_tone(audio[:, 0], frequency)
		assert db(level / 0.9) == pytest.approx(0, abs=0.05)
		assert db(rest / (level / np.sqrt(2))) < -85


@pytest.mark.parametrize("time_constant", [50, 75])
@pytest.mark.parametrize("carrier_to_noise", [40, 20, 12])
def test_wfm_is_as_good_as_the_reference(run_dsp, carrier_to_noise, time_constant):
	"""The noise is in 200 kHz, the width of the channel"""
	rate, offset = 2_000_000, 400_000
	signal = wfm_tone(1000, rate, offset=offset)
	signal = signal + noise(len(signal)) / np.sqrt(2) * 10 ** (-carrier_to_noise / 20) * np.sqrt(rate / 200_000)
	audio = receive(run_dsp, signal, rate, offset, de_emphasis=time_constant)[:, 0]
	expected = radio.receive_wfm(signal.astype(np.complex64), rate, offset, time_constant=time_constant / 1e6)
	count = min(len(audio), len(expected))
	assert abs(len(audio) - len(expected)) <= 1
	assert np.abs(audio[:count] - expected[:count]).max() < 1e-5

	level, rest = measure_tone(audio[4800:], 1000)
	# The theory for FM with this deviation and filter. That is without the de-emphasis, which helps by almost 10 dB.
	plain = carrier_to_noise + db(0.9) + 10 * np.log10(3 * 200_000 * 75_000 ** 2 / (2 * 15_000 ** 3))
	assert db(level / np.sqrt(2) / rest) > plain + 9


@pytest.mark.parametrize("block", BLOCKS)
def test_radio_works_with_blocks_of_any_length(run_dsp, block):
	signal = wfm_tone(1000, 2_000_000, seconds=0.1, offset=-600_000)
	whole = receive(run_dsp, signal, 2_000_000, -600_000, block=len(signal))
	# It is as long as the signal
	assert abs(len(whole) - 4800) <= 1
	result = receive(run_dsp, signal, 2_000_000, -600_000, block=block)
	assert abs(len(result) - 4800) <= 1
	assert np.abs(result[:4799] - whole[:4799]).max() < 1e-5


@pytest.mark.parametrize("case", [(190_000, 200_000, 250_000), (170_000, 150_000, 200_000)], ids=str)
def test_wfm_filter_keeps_the_neighbour_out(run_dsp, case):
	"""A station at this distance, ten times as strong, disturbs only the radio with the wider filter"""
	distance, narrow, wide = case
	signal = wfm_tone(1000, 2_000_000) + 10 * wfm_tone(400, 2_000_000, offset=distance)

	def disturbance(filter_width):
		level, rest = measure_tone(receive(run_dsp, signal, 2_000_000, 0, filter_width)[4800:, 0], 1000)
		return db(rest / level)

	assert disturbance(narrow) < -60
	assert disturbance(wide) > -20


@pytest.mark.parametrize("case", [(2_000_000, 900_001.5), (2_000_000, -900_001.5), (2_000_000, 5e6), (125_000, 0)],
	ids=str)
def test_radio_is_silent_while_its_band_is_not_in_the_span(run_dsp, case):
	rate, offset = case
	signal = wfm_tone(1000, rate, offset=offset)
	audio = receive(run_dsp, signal, rate, offset)
	assert abs(len(audio) - AUDIO_RATE) <= 1
	assert np.all(audio == 0)


def test_radio_works_at_the_edge_of_the_span(run_dsp):
	for offset in (900_000.5, -900_000.5):
		signal = wfm_tone(1000, 2_000_000, offset=offset)
		level, _ = measure_tone(receive(run_dsp, signal, 2_000_000, offset)[4800:, 0], 1000)
		# The last part of the span isn't clean, so it is only about right
		assert db(level / 0.9) == pytest.approx(0, abs=0.5)


def test_radio_receives_the_generated_station(run_dsp, band_file):
	samples = sigmf.from_bytes(band_file.with_suffix(".sigmf-data").read_bytes(), "ci16_le")
	audio = receive(run_dsp, samples, band.SAMPLE_RATE, band.WFM.offset)
	assert len(audio) == pytest.approx(band.DEFAULT_SECONDS * AUDIO_RATE, abs=1)
	# The whole deviation is also for the pilot tone and the RDS, and each channel has half of the rest
	expected = band.WFM.tones["amplitude"] * (1 - 0.09 - 0.05) / 2
	rest = audio[4800:, 0]
	for side in ("left", "right"):
		amplitude, rest = split_tone(rest, band.WFM.tones[side])
		assert db(amplitude / expected) == pytest.approx(0, abs=0.1)
	# The pilot tone, the stereo signal and the RDS are gone
	assert db(np.sqrt(np.mean(rest ** 2)) / expected) < -50
