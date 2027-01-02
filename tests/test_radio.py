# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""Compares the parts of a radio with their references, and checks what the whole radio promises"""
import functools
import json

import numpy as np
import pytest

from .reference import front_end, radio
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
	assert np.abs(result - front_end.shift(samples, 20e6, shift)).max() < 2e-6


def test_frequency_shift_stays_exact(run_dsp):
	"""Ten seconds at 2 MS/s: an error of the frequency or the phase would add up"""
	ones = np.ones(20_000_000, np.complex64)
	result = run_dsp("shift", ones, np.complex64, rate=2e6, shift=-712_345.678, second_shift=-712_345.678,
		block=131_072)
	end = slice(len(ones) - 1000, None)
	assert np.abs(result[end] - front_end.shift(ones, 2e6, -712_345.678)[end]).max() < 1e-6
	assert np.abs(np.abs(result) - 1).max() < 1e-6


def test_frequency_shift_changes_without_a_jump(run_dsp):
	result = run_dsp("shift", np.ones(2000, np.complex64), np.complex64, rate=1e6, shift=10_000, second_shift=-30_000,
		block=1001)
	steps = np.angle(result[1:] / result[:-1]) * 1e6 / (2 * np.pi)
	# The last of these leads over the change
	assert np.allclose(steps[:1001], 10_000, atol=1)
	assert np.allclose(steps[1001:], -30_000, atol=1)


# Input rate, output rate, passband, clean band. The third band is too wide for its input, and the last one but one has
# a clean band that is too wide for the rate after the decimation.
CONVERSIONS = [(2e6, 384e3, 140e3, 140e3), (20e6, 384e3, 140e3, 140e3), (250e3, 384e3, 140e3, 140e3),
	(12.5e6 / 16, 48e3, 20e3, 24e3), (20e6, 48e3, 20e3, 24e3)]


def down_convert(run_dsp, samples, conversion, center, block):
	input_rate, output_rate, passband, clean = conversion
	return run_dsp("down_convert", samples, np.complex64, input_rate=input_rate, output_rate=output_rate,
		passband=passband, clean=clean, center=center, block=block)


@pytest.mark.parametrize("block", BLOCKS)
@pytest.mark.parametrize("conversion", CONVERSIONS, ids=str)
def test_down_converter(run_dsp, conversion, block):
	samples = noise(100_000)
	center = 0.1 * conversion[0]
	result = down_convert(run_dsp, samples, conversion, center, block)
	expected = radio.down_convert(samples, *conversion, center)
	assert abs(len(result) - len(expected)) <= 1
	count = min(len(result), len(expected))
	assert np.abs(result[:count] - expected[:count]).max() < 1e-4 * np.abs(expected).max()


@pytest.mark.parametrize("conversion", CONVERSIONS, ids=str)
def test_down_converter_keeps_its_band_and_nothing_else(run_dsp, conversion):
	input_rate, output_rate, passband, clean = conversion
	decimated_rate = input_rate / radio.decimation(input_rate, output_rate, passband)
	passband = min(passband, 0.45 * decimated_rate)
	clean = min(clean, 0.45 * decimated_rate)
	center = -0.13 * input_rate

	def level(offset):
		"""Of a tone at this distance from the centre, and of the strongest other line in the clean band"""
		samples = tone(center + offset, input_rate, round(input_rate * 0.02))
		result = down_convert(run_dsp, samples, conversion, center, 100_000)[200:]
		time = np.arange(len(result)) / output_rate
		amplitude = np.mean(result * np.exp(-2j * np.pi * offset * time))
		window = np.kaiser(len(result), 14)
		rest = np.fft.fft((result - amplitude * np.exp(2j * np.pi * offset * time)) * window) / window.sum()
		is_clean = np.abs(np.fft.fftfreq(len(result), 1 / output_rate)) <= clean
		return db(amplitude), db(np.abs(rest[is_clean]).max())

	for share in (0, 0.5, -0.99, 0.99):
		wanted, rest = level(share * passband)
		assert wanted == pytest.approx(0, abs=0.015)
		assert rest < -78
	# From just outside, so that it would be folded onto the passband, and from far away
	assert level(output_rate - 0.99 * passband)[1] < -78 or output_rate - 0.99 * passband > input_rate / 2
	random = np.random.default_rng(1)
	for distance in (-output_rate, 2.1 * output_rate, 0.49 * input_rate, *random.uniform(-0.5, 0.5, 12) * input_rate,
			*(decimated_rate * random.integers(1, 9, 8) + random.uniform(-clean, clean, 8))):
		if output_rate < abs(distance) < input_rate / 2:
			assert level(distance)[1] < -78, distance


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


def receive_with(run_dsp, samples, rate, offset, *settings, every=1, block=16_000):
	"""The audio, as two columns. The radio's settings are those of its JSON, and several take turns after every so many
	blocks."""
	return run_dsp("receive", samples.astype(np.complex64), np.float32, rate=rate, offset=offset,
		settings="|".join(json.dumps(each) for each in settings), every=every, block=block).reshape(-1, 2)


def receive(run_dsp, samples, rate, offset, filter=200_000, de_emphasis=50, block=16_000):
	"""In WFM"""
	settings = {"wfm": {"common": {"lowEdge": -filter / 2, "highEdge": filter / 2}, "deEmphasis": de_emphasis}}
	return receive_with(run_dsp, samples, rate, offset, settings, block=block)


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
	both = receive(run_dsp, signal, rate, offset, de_emphasis=time_constant)
	expected = radio.receive_wfm(signal.astype(np.complex64), rate, offset, time_constant=time_constant / 1e6)
	count = min(len(both), len(expected))
	assert abs(len(both) - len(expected)) <= 1
	# It fades in at the start
	assert np.abs(both[4800:count, 0] - expected[4800:count].real).max() < 1e-5
	assert np.abs(both[4800:count, 1] - expected[4800:count].imag).max() < 1e-5
	audio = both[:, 0]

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
	# A filter may deliver a sample with the next call, so the fade-in at the start may come one sample later
	assert np.abs(result[:4799] - whole[:4799]).max() < 0.01
	assert np.abs(result[3200:4799] - whole[3200:4799]).max() < 1e-5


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
	# The whole deviation is also for the pilot tone and the RDS
	expected = band.WFM.tones["amplitude"] * (1 - 0.09 - 0.05)
	for channel, (side, other) in enumerate([("left", "right"), ("right", "left")]):
		amplitude, rest = split_tone(audio[4800:, channel], band.WFM.tones[side])
		assert db(amplitude / expected) == pytest.approx(0, abs=0.1)
		# In stereo, the other channel's tone is hardly there
		crosstalk, rest = split_tone(rest, band.WFM.tones[other])
		assert db(crosstalk / expected) < -50
		# The pilot tone, what is left of the stereo signal, and the RDS are gone
		assert db(np.sqrt(np.mean(rest ** 2)) / expected) < -55


# NFM, AM, SSB and CW

AGC_BLOCK = 777


def run_automatic_gain(run_dsp, audio, levels, hang=0.0, decay=1.0, max_gain=radio.AGC_MAX_GAIN, fixed_gain=None,
	resets=(), changes=()):
	"""The C++ automatic gain. changes: (block, {name: value}) in order, settings that change before that block.
	resets: the blocks before which it is reset"""
	settings = {"hang": hang, "decay": decay, "max_gain": max_gain, "fixed_gain": fixed_gain}
	blocks = 1 + max([block + 1 for block in resets] + [block for block, _ in changes], default=0)
	lists = {name: [] for name in settings}
	for block in range(blocks):
		for start, new in changes:
			if start == block:
				settings.update(new)
		for name, value in settings.items():
			lists[name].append(str(value or 0))
	arguments = {name: "|".join(values) for name, values in lists.items()}
	arguments["reset"] = "|".join(str(int(block in resets)) for block in range(blocks))
	samples = (audio + 1j * levels).astype(np.complex64)
	return run_dsp("automatic_gain", samples, np.float32, rate=AUDIO_RATE, block=AGC_BLOCK, **arguments)


AGC_CASES = {
	"am slow": {"decay": 1},
	"am fast": {"decay": 0.2},
	"ssb slow": {"hang": 0.5, "decay": 1},
	"ssb fast": {"hang": 0.2, "decay": 0.2},
	"cw slow": {"hang": 0.3, "decay": 0.5},
	"cw fast": {"hang": 0.1, "decay": 0.1},
	"low highest gain": {"hang": 0.05, "decay": 0.05, "max_gain": 10},
	"fixed": {"fixed_gain": 1000},
	"to fixed": {"hang": 0.2, "decay": 0.2, "changes": [(1, {"fixed_gain": 3})]},
	# While the hang lasts, which the fixed gain ends
	"to fixed and back": {"hang": 0.2, "decay": 0.2, "changes": [(20, {"fixed_gain": 3}), (25, {"fixed_gain": None})]},
	"hang shortened while it lasts": {"hang": 1, "decay": 0.2, "changes": [(26, {"hang": 0.1})]},
	"highest gain lowered": {"decay": 0.05, "changes": [(1, {"max_gain": 20})]},
}


@pytest.mark.parametrize("case", AGC_CASES.keys())
@pytest.mark.parametrize("reset", [0, 1])
def test_automatic_gain_is_like_the_reference(run_dsp, case, reset):
	random = np.random.default_rng(2)
	count = AUDIO_RATE
	# Weak, then a strong burst, then weak again, with a gap in the burst that is shorter than the hang
	time = np.arange(count)
	burst = (time > 10_000) & (time < 18_000) & ~((time > 12_000) & (time < 13_000))
	strength = np.where(burst, 0.5, 0.002)
	levels = (strength * (1 + 0.5 * random.random(count))).astype(np.float32)
	audio = (levels * random.uniform(-1, 1, count)).astype(np.float32)
	settings = dict(AGC_CASES[case])
	changes = settings.pop("changes", [])
	result = run_automatic_gain(run_dsp, audio, levels, resets=[0] * reset, changes=changes, **settings)
	expected = radio.automatic_gain(audio, levels, **settings, level=0 if reset else radio.AGC_TARGET / 100,
		changes=[(block * AGC_BLOCK, new) for block, new in changes])
	assert np.abs(result - expected).max() < 1e-4 * np.abs(expected).max()
	if "fixed_gain" not in settings and not changes:
		# Audio that isn't higher than its level never exceeds the target, not even when the burst begins
		assert np.abs(result).max() <= radio.AGC_TARGET * 1.0001


def test_automatic_gain_forgets_the_signal_before_a_reset(run_dsp):
	"""After a strong signal, in the middle of a piece and of the hang: nothing of it comes out any more"""
	random = np.random.default_rng(4)
	start = 20 * AGC_BLOCK
	strength = np.where(np.arange(AUDIO_RATE) < start, 0.5, 0.002)
	levels = (strength * (1 + 0.5 * random.random(AUDIO_RATE))).astype(np.float32)
	audio = (levels * random.uniform(-1, 1, AUDIO_RATE)).astype(np.float32)
	result = run_automatic_gain(run_dsp, audio, levels, hang=0.5, resets=[20])
	expected = radio.automatic_gain(audio[start:], levels[start:], hang=0.5, level=0)
	assert np.abs(result[start:] - expected).max() < 1e-4 * np.abs(expected).max()


def constant_gain(run_dsp, strength, **settings):
	"""The C++ automatic gain on a signal whose audio is its level, so the output is the gain times the level"""
	levels = np.asarray(strength, np.float32)
	result = run_automatic_gain(run_dsp, levels, levels, **settings)
	delayed = np.concatenate([np.zeros(2 * radio.AGC_PIECE, np.float32), levels])[:len(levels)]
	return result[2 * radio.AGC_PIECE:] / delayed[2 * radio.AGC_PIECE:]


def test_automatic_gain_holds_for_the_hang_then_decays(run_dsp):
	"""After a step down by 40 dB the gain stays for the hang, and then rises with the time constant"""
	hang, decay = 0.3, 0.5
	strength = np.where(np.arange(4 * AUDIO_RATE) < AUDIO_RATE, 0.25, 0.0025)
	gain = constant_gain(run_dsp, strength, hang=hang, decay=decay)
	step = AUDIO_RATE - 2 * radio.AGC_PIECE
	loud = radio.AGC_TARGET / 0.25
	assert gain[step + round((hang - 0.01) * AUDIO_RATE)] == pytest.approx(loud, rel=1e-4)
	assert gain[step + round((hang + decay + 0.01) * AUDIO_RATE)] == pytest.approx(loud * np.e, rel=0.05)
	# Then it reaches the gain of the weak signal, and stays there
	assert gain[-1] == pytest.approx(radio.AGC_TARGET / 0.0025, rel=1e-4)


@pytest.mark.parametrize("hang", [0, 0.2])
def test_a_slightly_weaker_signal_gets_its_gain_after_the_hang(run_dsp, hang):
	"""4 dB weaker for 1.5 s: the gain stays for the hang, and then rises to that of the weaker signal"""
	strength = np.where(np.arange(2 * AUDIO_RATE) < AUDIO_RATE // 2, 0.25, 0.25 * 10 ** (-4 / 20))
	gain = constant_gain(run_dsp, strength, hang=hang, decay=0.1)
	loud, quiet = radio.AGC_TARGET / 0.25, radio.AGC_TARGET / strength[-1]
	step = AUDIO_RATE // 2 - 2 * radio.AGC_PIECE
	assert gain[step + round((hang - 0.01) * AUDIO_RATE)] == pytest.approx(loud, rel=1e-4 if hang else 0.2)
	assert gain[-1] == pytest.approx(quiet, rel=1e-4)


def test_noise_rises_only_to_the_highest_gain(run_dsp):
	strength = np.full(AUDIO_RATE, 1e-6)
	for max_gain in (10, 1e5):
		gain = constant_gain(run_dsp, strength, decay=0.05, max_gain=max_gain)
		assert gain.max() <= max_gain * 1.0001
		assert gain[-1] == pytest.approx(max_gain, rel=1e-4)


def test_a_fixed_gain_multiplies_exactly(run_dsp):
	random = np.random.default_rng(3)
	strength = random.uniform(1e-4, 0.5, AUDIO_RATE)
	gain = constant_gain(run_dsp, strength, fixed_gain=31.6)
	# After the first piece, in which it moves from the gain at the start
	assert np.abs(gain[radio.AGC_PIECE:] / 31.6 - 1).max() < 1e-4


def am_signal(rate, seconds, offset=0, modulation=0.5, tone_frequency=1000, carrier_to_noise=None, phase=1.0):
	time = np.arange(round(seconds * rate)) / rate
	carrier = np.exp(1j * (2 * np.pi * offset * time + phase))
	signal = (1 + modulation * np.cos(2 * np.pi * tone_frequency * time)) * carrier
	if carrier_to_noise is not None:
		# In 9 kHz
		signal = signal + noise(len(signal), 3) / np.sqrt(2) * 10 ** (-carrier_to_noise / 20) * np.sqrt(rate / 9_000)
	return signal.astype(np.complex64)


@pytest.mark.parametrize("sync", [0, 1])
def test_am_demodulator_is_like_the_reference(run_dsp, sync):
	signal = radio.filter_band(am_signal(AUDIO_RATE, 1, offset=300, carrier_to_noise=15), AUDIO_RATE, 300, -4500, 4500)
	signal = signal.astype(np.complex64)
	result = run_dsp("demodulate_am", signal, np.float32, rate=AUDIO_RATE, sync=sync, reset_after=0, block=1000)
	result = result.reshape(-1, 2)
	audio, levels = radio.demodulate_am(signal, sync)
	assert np.abs(result[:, 0] - audio).max() < 1e-4
	assert np.abs(result[:, 1] - levels).max() < 1e-4


@pytest.mark.parametrize("sync", [0, 1])
def test_am_demodulator_starts_again_for_another_signal(run_dsp, sync):
	"""After a reset, nothing is left of the signal before: neither the carrier's level nor its frequency"""
	first = am_signal(AUDIO_RATE, 0.5, offset=300, carrier_to_noise=30)
	second = 0.1 * am_signal(AUDIO_RATE, 0.5, offset=-2000, carrier_to_noise=30, phase=2.0)
	both = np.concatenate([first, second]).astype(np.complex64)
	arguments = {"rate": AUDIO_RATE, "sync": sync, "block": 1000}
	result = run_dsp("demodulate_am", both, np.float32, reset_after=len(first) // 1000, **arguments).reshape(-1, 2)
	fresh = run_dsp("demodulate_am", second.astype(np.complex64), np.float32, reset_after=0, **arguments)
	assert np.array_equal(result[len(first):], fresh.reshape(-1, 2))


@pytest.mark.parametrize("offset", [0, 300, 3000])
@pytest.mark.parametrize("carrier_to_noise", [40, 10])
def test_sync_am_finds_the_carrier(run_dsp, offset, carrier_to_noise):
	"""Even a carrier further away than the loop's bandwidth, and in noise"""
	signal = am_signal(2_000_000, 1, offset=200_000 + offset, carrier_to_noise=carrier_to_noise)
	settings = {"mode": "Am", "am": {"detector": "Sync"}}
	audio = receive_with(run_dsp, signal, 2_000_000, 200_000, settings)[:, 0]
	# While the loop finds the carrier, the audio has some distortion, which depends on the phases by chance
	level, rest = measure_tone(audio[AUDIO_RATE * 2 // 5:], 1000)
	# The carrier becomes the target, so the tone is half of it
	assert db(level / (radio.AGC_TARGET * 0.5)) == pytest.approx(0, abs=0.5)
	# As good as the envelope with a strong signal, and better with a weak one
	settings = {"mode": "Am", "am": {"detector": "Envelope"}}
	envelope = receive_with(run_dsp, signal, 2_000_000, 200_000, settings)[:, 0]
	_, envelope_rest = measure_tone(envelope[AUDIO_RATE * 2 // 5:], 1000)
	assert db(rest / envelope_rest) < 0.5


def test_sync_am_hisses_like_the_envelope_without_a_carrier(run_dsp):
	"""Between stations, the carrier mustn't jump up and down, as that is heard as a low motorboat"""
	rate = 250_000
	signal = 1e-3 * noise(rate * 4, 5)
	shares = []
	for detector in ("Envelope", "Sync"):
		audio = receive_with(run_dsp, signal, rate, 0, {"mode": "Am", "am": {"detector": detector}})[AUDIO_RATE:, 0]
		power = np.abs(np.fft.rfft(audio)) ** 2
		frequencies = np.fft.rfftfreq(len(audio), 1 / AUDIO_RATE)
		shares.append(power[frequencies < 50].sum() / power.sum())
	assert shares[0] < 0.03
	assert shares[1] < 0.03


@pytest.mark.parametrize("de_emphasis", [0, 1])
@pytest.mark.parametrize("cut", [0, 1])
def test_nfm_demodulator_is_like_the_reference(run_dsp, de_emphasis, cut):
	audio = modulation.tone(800, 1, AUDIO_RATE, 0.6) + modulation.tone(88.5, 1, AUDIO_RATE, 0.1)
	signal = modulation.frequency_modulate(audio, AUDIO_RATE, 2_500) + 0.05 * noise(AUDIO_RATE)
	signal = radio.filter_band(signal, AUDIO_RATE, 300, -6_250, 6_250).astype(np.complex64)
	result = run_dsp("demodulate_nfm", signal, np.float32, edge=6_250, de_emphasis=de_emphasis, cut=cut, block=1000)
	expected = radio.demodulate_nfm(signal, 6_250, de_emphasis, cut)
	assert np.abs(result - expected).max() < 1e-4


@functools.cache
def band_samples():
	"""Long enough for the CW's text"""
	return band.generate(4).astype(np.complex64)


NARROW = {
	"Nfm": (band.NFM, {}),
	"Am": (band.AM, {}),
	"Usb": (band.USB, {}),
	"Lsb": (band.LSB, {}),
	"Cw": (band.CW, {}),
	"Am, envelope": (band.AM, {"am": {"detector": "Envelope"}}),
	"Usb, AGC off": (band.USB, {"ssb": {"agc": {"isOn": False, "fixedGain": 35}}}),
	"Cw, slow": (band.CW, {"cw": {"common": {"lowEdge": -250, "highEdge": 250}, "agc": {"hang": 0.3, "decay": 0.5},
		"pitch": 500}}),
	"Am, low highest gain": (band.AM, {"am": {"agc": {"decay": 0.05, "maxGain": 30}}}),
	"Nfm, flat": (band.NFM, {"nfm": {"deEmphasis": False, "cutSubAudio": False}}),
	"Am, blanker and notch": (band.AM, {"am": {"noiseBlanker": True, "autoNotch": True}}),
	"Lsb, high reduction": (band.LSB, {"ssb": {"noiseBlanker": False, "autoNotch": False, "noiseReduction": "High"}}),
	"Cw, no filter": (band.CW, {"cw": {"peakFilter": False, "noiseBlanker": False}}),
}


# The defaults of the AGC in each mode: AM and SSB slow, CW fast
AGC_DEFAULTS = {"Am": {"hang": 0, "decay": 1}, "Usb": {"hang": 0.5, "decay": 1}, "Lsb": {"hang": 0.5, "decay": 1},
	"Cw": {"hang": 0.1, "decay": 0.1}}


def reference_agc(mode, settings):
	"""The arguments of radio.automatic_gain() for a mode's AGC settings, as in the radio's JSON"""
	agc = {**AGC_DEFAULTS[mode], "maxGain": 100, "fixedGain": 40, "isOn": True, **settings}
	return {"hang": agc["hang"], "decay": agc["decay"], "max_gain": 10 ** (agc["maxGain"] / 20),
		"fixed_gain": None if agc["isOn"] else 10 ** (agc["fixedGain"] / 20)}


@pytest.mark.parametrize("case", NARROW.keys())
def test_narrow_modes_are_like_the_reference(run_dsp, case):
	signal, settings = NARROW[case]
	mode = case.split(",")[0]
	samples = band_samples()
	audio = receive_with(run_dsp, samples, band.SAMPLE_RATE, signal.offset, {"mode": mode, **settings})[:, 0]

	defaults = {"Nfm": (-6250, 6250), "Am": (-4500, 4500), "Usb": (300, 2700), "Lsb": (-2700, -300), "Cw": (-250, 250)}
	low, high = defaults[mode]
	options = next(iter(settings.values()), {})
	agc = reference_agc(mode, options.get("agc", {})) if mode != "Nfm" else None
	expected = radio.receive_narrow(samples, band.SAMPLE_RATE, signal.offset, mode.lower(), low, high,
		agc=agc, de_emphasis_on=options.get("deEmphasis", True),
		cut_sub_audio=options.get("cutSubAudio", True), synchronous=options.get("detector", "Sync") == "Sync",
		pitch=options.get("pitch", 700), blanker=options.get("noiseBlanker"), notch=options.get("autoNotch"),
		reduction=options.get("noiseReduction"), peak_filter=options.get("peakFilter", True))
	# After the radio has faded in
	start = AUDIO_RATE // 10
	count = min(len(audio), len(expected))
	assert abs(len(audio) - len(expected)) <= 1
	assert np.abs(audio[start:count] - expected[start:count]).max() < 1e-4 * max(1, np.abs(expected).max())


def receive_band(run_dsp, signal, settings):
	return receive_with(run_dsp, band_samples(), band.SAMPLE_RATE, signal.offset, settings)[AUDIO_RATE // 5:, 0]


def test_nfm_gives_the_tone_of_the_band(run_dsp):
	audio = receive_band(run_dsp, band.NFM, {"mode": "Nfm"})
	# 5 kHz of deviation is the full scale. The de-emphasis is the same as none at 1 kHz.
	de_emphasis = np.hypot(1, 2 * np.pi * 1000 * 750e-6) / np.hypot(1, 2 * np.pi * band.NFM.tones["tone"] * 750e-6)
	expected = band.NFM.tones["amplitude"] * 2_500 / 5_000 * de_emphasis
	level, rest = measure_tone(audio, band.NFM.tones["tone"])
	assert db(level / expected) == pytest.approx(0, abs=0.2)
	# The tone of the tone squelch is cut
	ctcss, _ = measure_tone(audio, band.NFM.tones["ctcss"])
	assert db(ctcss / level) < -60
	assert db(rest / level) < -25
	# Without the cut it is there
	flat = receive_band(run_dsp, band.NFM, {"mode": "Nfm", "nfm": {"deEmphasis": False, "cutSubAudio": False}})
	ctcss, _ = measure_tone(flat, band.NFM.tones["ctcss"])
	assert db(ctcss / (0.12 * 2_500 / 5_000)) == pytest.approx(0, abs=0.2)


def test_tone_squelch_opens_the_radio_only_for_its_tone(run_dsp):
	"""The band's NFM signal sends 88.5 Hz"""
	opened = receive_band(run_dsp, band.NFM, {"mode": "Nfm", "nfm": {"toneSquelch": band.NFM.tones["ctcss"]}})
	# It hears the tone within about 0.1 s
	later = slice(AUDIO_RATE // 5, None)
	level, _ = measure_tone(opened[later], band.NFM.tones["tone"])
	free, _ = measure_tone(receive_band(run_dsp, band.NFM, {"mode": "Nfm"})[later], band.NFM.tones["tone"])
	assert db(level / free) == pytest.approx(0, abs=0.1)
	closed = receive_band(run_dsp, band.NFM, {"mode": "Nfm", "nfm": {"toneSquelch": 91.5}})
	assert np.abs(closed).max() == 0


def test_nfm_without_de_emphasis_keeps_the_audio_up_to_the_filter(run_dsp):
	"""Data signals reach higher than voice. The audio ends where the filter does."""
	rate, offset = 2_000_000, -250_000
	high = modulation.tone(9_000, 1, rate, 0.4)
	signal = modulation.frequency_modulate(high, rate, 2_500) * tone(offset, rate, rate)
	common = {"lowEdge": -12_500, "highEdge": 12_500}
	settings = {"mode": "Nfm", "nfm": {"common": common, "deEmphasis": False, "cutSubAudio": False}}
	audio = receive_with(run_dsp, signal, rate, offset, settings)[AUDIO_RATE // 5:, 0]
	level, _ = measure_tone(audio, 9_000)
	# Less the droop of the FM demodulator, which takes the difference from one sample to the next
	assert db(level / (0.4 * 2_500 / 5_000 * np.sinc(9_000 / AUDIO_RATE))) == pytest.approx(0, abs=0.1)
	# With a narrower filter it is gone
	common = {"lowEdge": -6_250, "highEdge": 6_250}
	settings = {"mode": "Nfm", "nfm": {"common": common, "deEmphasis": False, "cutSubAudio": False}}
	audio = receive_with(run_dsp, signal, rate, offset, settings)[AUDIO_RATE // 5:, 0]
	assert db(measure_tone(audio, 9_000)[0] / (0.4 * 2_500 / 5_000)) < -40


def test_am_detector_changes_while_it_receives(run_dsp):
	"""Overmodulated, the envelope distorts the tone and sync doesn't"""
	rate, offset = 2_000_000, -250_000
	signal = am_signal(rate, 1.6, offset=offset, modulation=1.5)
	envelope, sync = [{"mode": "Am", "am": {"detector": detector}} for detector in ("Envelope", "Sync")]
	audio = receive_with(run_dsp, signal, rate, offset, envelope, sync, every=100)[:, 0]
	before = measure_tone(audio[int(0.3 * AUDIO_RATE):int(0.8 * AUDIO_RATE)], 1000)
	after = measure_tone(audio[int(1.1 * AUDIO_RATE):], 1000)
	assert db(before[1] / before[0]) > -20
	assert db(after[1] / after[0]) < -40


@pytest.mark.parametrize("detector", ["Envelope", "Sync"])
def test_am_gives_the_tone_of_the_band(run_dsp, detector):
	audio = receive_band(run_dsp, band.AM, {"mode": "Am", "am": {"detector": detector}})
	level, rest = measure_tone(audio, band.AM.tones["tone"])
	# The carrier is at the target
	assert db(level / (radio.AGC_TARGET * band.AM.tones["amplitude"])) == pytest.approx(0, abs=0.2)
	assert db(rest / level) < -25


@pytest.mark.parametrize("signal", [band.USB, band.LSB], ids=["USB", "LSB"])
def test_ssb_gives_the_tones_of_the_band(run_dsp, signal):
	# The automatic notch would take the steady tones away, and the noise reduction weaken them
	ssb = {"autoNotch": False, "noiseReduction": "Off"}
	audio = receive_band(run_dsp, signal, {"mode": signal.name.capitalize(), "ssb": ssb})
	rest = audio
	# The peaks of the two tones together are at the target
	for name in ("low", "high"):
		level, rest = split_tone(rest, signal.tones[name])
		assert db(np.abs(level) / (radio.AGC_TARGET / 2)) == pytest.approx(0, abs=0.3)
	assert db(np.sqrt(np.mean(rest ** 2)) / (radio.AGC_TARGET / 2)) < -25


def test_cw_gives_the_keyed_tone_of_the_band(run_dsp):
	for pitch in (500, 800):
		audio = receive_band(run_dsp, band.CW, {"mode": "Cw", "cw": {"pitch": pitch}})
		spectrum = np.abs(np.fft.rfft(audio))
		assert np.argmax(spectrum) / len(audio) * AUDIO_RATE == pytest.approx(pitch, abs=5)
		# The key is down at full level, up in silence
		at_zero = front_end.shift(audio.astype(complex), AUDIO_RATE, -pitch)
		envelope = np.abs(np.convolve(at_zero, np.ones(240) / 240, "same"))
		assert np.max(envelope) == pytest.approx(radio.AGC_TARGET / 2, rel=0.05)
		assert np.min(envelope) < 0.01 * radio.AGC_TARGET


@pytest.mark.parametrize("mode", ["Usb", "Lsb"])
def test_the_other_sideband_is_suppressed(run_dsp, mode):
	"""A tone in the wrong sideband, compared with one in the right one, with the same gain"""
	rate, offset = 2_000_000, 300_000
	sign = 1 if mode == "Usb" else -1
	settings = {"mode": mode, "ssb": {"common": {"lowEdge": 300, "highEdge": 2700}, "agc": {"isOn": False}}}
	levels = []
	for side in (sign, -sign):
		for frequency in (400, 1000, 2600):
			signal = 0.01 * tone(offset + side * frequency, rate, rate)
			audio = receive_with(run_dsp, signal, rate, offset, settings)[AUDIO_RATE // 5:, 0]
			levels.append(np.sqrt(np.mean(audio ** 2)))
	right, wrong = np.array(levels[:3]), np.array(levels[3:])
	assert np.all(right > 0.1)
	assert db(wrong.max() / right.min()) < -60


def test_a_fixed_gain_sets_the_loudness(run_dsp):
	"""The same tone with a fixed gain of 0 and of 20 dB: 20 dB louder, whatever its strength"""
	rate, offset = 2_000_000, 300_000
	levels = []
	for gain in (0, 20):
		settings = {"mode": "Usb", "ssb": {"noiseBlanker": False, "autoNotch": False, "noiseReduction": "Off",
			"agc": {"isOn": False, "fixedGain": gain}}}
		signal = 0.001 * tone(offset + 1000, rate, rate)
		audio = receive_with(run_dsp, signal, rate, offset, settings)[AUDIO_RATE // 5:, 0]
		levels.append(np.sqrt(np.mean(audio ** 2)))
	assert db(levels[1] / levels[0]) == pytest.approx(20, abs=0.01)


def test_switching_modes_does_not_click(run_dsp):
	"""A tone that USB makes audible, and some of the other modes too. A click is a jump from one sample to the next."""
	rate, offset = 2_000_000, 500_000
	signal = 0.1 * am_signal(rate, 3, offset=offset + 1000, modulation=0.3, tone_frequency=400)
	modes = ["Wfm", "Usb", "Nfm", "Lsb", "Am", "Usb", "Cw", "Am", "Wfm", "Usb"]
	settings = [{"mode": mode, "am": {"detector": "Sync"}} for mode in modes]
	# 5 ms blocks, 0.25 s each
	audio = receive_with(run_dsp, signal, rate, offset, *settings, every=50, block=10_000)[:, 0]
	jumps = np.abs(np.diff(audio))
	# The steepest that the strongest tone can be: that of USB at 1 kHz, with the sidebands at 600 and 1400 Hz
	steepest = radio.AGC_TARGET * 2 * np.pi * 1400 / AUDIO_RATE
	assert jumps.max() < steepest
	# Every mode was heard
	parts = audio[:len(audio) // 12_000 * 12_000].reshape(-1, 12_000)
	assert np.count_nonzero(np.abs(parts).max(axis=1) > 0.05) >= 5


@pytest.mark.parametrize("mode", ["Nfm", "Am", "Usb"])
def test_squelch_opens_only_for_the_signal(run_dsp, mode):
	"""The signal comes and goes every half second, in noise far below it"""
	rate, offset = 2_000_000, -250_000
	time = np.arange(3 * rate) / rate
	keyed = (np.floor(time * 2) % 2 == 1).astype(np.complex64)
	if mode == "Nfm":
		voice = modulation.tone(1000, 3, rate)
		signal = modulation.frequency_modulate(voice, rate, 2_500) * tone(offset, rate, len(time))
	else:
		signal = am_signal(rate, 3, offset=offset)
	signal = keyed * 0.03 * signal + 1e-4 * noise(len(time))
	common = {"lowEdge": 300, "highEdge": 2700} if mode == "Usb" else {}
	settings = {"mode": mode, mode.lower() if mode != "Usb" else "ssb": {"common": {**common, "squelch": -50}}}
	audio = receive_with(run_dsp, signal, rate, offset, settings)[:, 0]
	hold = 0.5 if mode == "Usb" else 0.05
	for start in np.arange(0.5, 3, 0.5):
		half = audio[int(start * AUDIO_RATE):int((start + 0.5) * AUDIO_RATE)]
		is_on = round(start * 2) % 2 == 1
		closed = half[int((hold + 0.05) * AUDIO_RATE):]
		if is_on:
			assert np.abs(half[AUDIO_RATE // 20:]).max() > 0.01
		elif mode != "Usb":
			# Closed after its hold, also without the signal's last sound
			assert np.all(closed == 0)
	# Without it, the noise is heard
	settings = {"mode": mode}
	audio = receive_with(run_dsp, signal, rate, offset, settings)[:, 0]
	assert np.abs(audio[int(0.2 * AUDIO_RATE):int(0.45 * AUDIO_RATE)]).max() > 0.01


def comes_and_goes(mode, offset, rate, pattern):
	"""A signal whose level changes: pattern has the seconds and the level in dB of the full scale of each part, None
	for no signal at all. In NFM it carries a tone, in USB it is one."""
	lengths = [round(seconds * rate) for seconds, _ in pattern]
	levels = [0 if level is None else 10 ** (level / 20) for _, level in pattern]
	envelope = np.repeat(levels, lengths)
	if mode == "Nfm":
		voice = modulation.tone(1000, len(envelope) / rate, rate)
		signal = modulation.frequency_modulate(voice, rate, 2_500) * tone(offset, rate, len(envelope))
	else:
		signal = tone(offset + 1000, rate, len(envelope))
	return envelope * signal + 1e-4 * noise(len(envelope))


def silences(audio, after):
	"""Where the audio is exactly 0, in seconds, from the first sound after the given second on"""
	silent = np.concatenate([[False], audio == 0, [False]])
	edges = np.flatnonzero(silent[1:] != silent[:-1]) / AUDIO_RATE
	return [(start, end) for start, end in zip(edges[::2], edges[1::2]) if start > after]


@pytest.mark.parametrize("mode", ["Nfm", "Usb"])
def test_squelch_holds_through_gaps(run_dsp, mode):
	"""It stays open while the signal is gone for less than its hold, and closes soon after that"""
	rate, offset = 2_000_000, -250_000
	hold = 0.5 if mode == "Usb" else 0.05
	gap = 0.6 * hold
	signal = comes_and_goes(mode, offset, rate, [(0.3, -30), (gap, None), (0.3, -30), (1.0, None)])
	common = {"lowEdge": 300, "highEdge": 2700} if mode == "Usb" else {}
	settings = {"mode": mode, "nfm" if mode == "Nfm" else "ssb": {"common": {**common, "squelch": -50}}}
	audio = receive_with(run_dsp, signal, rate, offset, settings)[:, 0]
	found = silences(audio, 0.1)
	assert len(found) == 1
	# Measured from where the signal ends
	closed = found[0][0] - (0.6 + gap)
	assert hold < closed < hold + 0.03


def test_squelch_closes_3_db_below_where_it_opens(run_dsp):
	"""So that a signal near the threshold doesn't make it open and close all the time"""
	rate, offset = 2_000_000, -250_000
	signal = comes_and_goes("Nfm", offset, rate, [(0.4, -39), (0.4, -42), (0.4, -45)])
	settings = {"mode": "Nfm", "nfm": {"common": {"squelch": -40}}}
	audio = receive_with(run_dsp, signal, rate, offset, settings)[:, 0]
	found = silences(audio, 0.1)
	assert len(found) == 1
	assert 0.8 < found[0][0] < 0.9
