# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""WFM in stereo, and RDS"""
import functools
import json

import numpy as np
import pytest

from .reference import radio
from .signals import band, modulation, rds
from .test_radio import AUDIO_RATE, db, measure_tone, noise, receive_with

CHANNEL_RATE = 384_000


def broadcast(seconds, left=1000, right=1700, amplitude=0.5, pilot_from=0, pilot_level=0.09, rds_on=True,
	carrier_to_noise=None, rate=CHANNEL_RATE):
	"""An FM station at 0 Hz, with its stereo tones, the pilot from the given second on, and RDS with the band's name
	and text. The pilot's level may also be a function of the time in seconds. carrier_to_noise in dB, in 200 kHz."""
	count = round(seconds * rate)
	sides = [modulation.pre_emphasis(modulation.tone(tone, seconds, rate, amplitude), rate, 50e-6) if tone
		else np.zeros(count) for tone in (left, right)]
	bits = rds.station_bits(int(rds.BIT_RATE * seconds), band.PROGRAM_ID, band.STATION_NAME, band.RADIO_TEXT) \
		if rds_on else None
	# The audio keeps its level whatever the pilot's is
	multiplex = modulation.stereo_multiplex(*sides, rate, bits, pilot_level=0.09)
	time = np.arange(count) / rate
	level = np.where(time < pilot_from, 0, pilot_level(time) if callable(pilot_level) else pilot_level)
	multiplex += (level - 0.09) * np.sin(2 * np.pi * modulation.PILOT * time)
	signal = modulation.frequency_modulate(multiplex, rate, 75_000)
	if carrier_to_noise is not None:
		signal = signal + noise(count, 5) / np.sqrt(2) * 10 ** (-carrier_to_noise / 20) * np.sqrt(rate / 200_000)
	return signal.astype(np.complex64), bits


def receive_stereo(run_dsp, signal, rate=CHANNEL_RATE, **wfm):
	settings = {"wfm": wfm}
	return receive_with(run_dsp, signal, rate, 0, settings)


def multiplex_of(signal):
	"""What the FM demodulator gives, through the radio's filter"""
	channel = radio.filter_band(signal, CHANNEL_RATE, 30_000, -100_000, 100_000)
	return radio.demodulate_fm(channel, CHANNEL_RATE, 75_000).astype(np.float32)


def test_stereo_decoder_is_like_the_reference(run_dsp):
	signal, _ = broadcast(0.5, carrier_to_noise=30)
	multiplex = multiplex_of(signal)
	result = run_dsp("decode_stereo", multiplex, np.complex64, block=1000)
	expected = radio.decode_stereo(multiplex)
	assert np.abs(result - expected).max() < 1e-4


def test_stereo_keeps_the_channels_apart(run_dsp):
	signal, _ = broadcast(1)
	audio = receive_stereo(run_dsp, signal)[AUDIO_RATE // 2:]
	left, right = audio[:, 0], audio[:, 1]
	# The station leaves room for the pilot and RDS
	expected = 0.5 * (1 - 0.09 - 0.05)
	assert db(measure_tone(left, 1000)[0] / expected) == pytest.approx(0, abs=0.2)
	assert db(measure_tone(right, 1700)[0] / expected) == pytest.approx(0, abs=0.2)
	assert db(measure_tone(left, 1700)[0] / expected) < -45
	assert db(measure_tone(right, 1000)[0] / expected) < -45


def test_stereo_needs_the_pilot_and_the_setting(run_dsp):
	signal, _ = broadcast(1, pilot_from=1)
	audio = receive_stereo(run_dsp, signal)
	assert np.array_equal(audio[:, 0], audio[:, 1])
	signal, _ = broadcast(1)
	audio = receive_stereo(run_dsp, signal, stereo=False)
	assert np.array_equal(audio[:, 0], audio[:, 1])


@pytest.mark.parametrize("level, is_stereo", [(0.025, False), (0.035, True)])
def test_stereo_needs_a_pilot_of_3_percent(run_dsp, level, is_stereo):
	"""Stations send it with 8 to 10% of the deviation"""
	signal, _ = broadcast(1, pilot_level=level)
	audio = receive_stereo(run_dsp, signal)[AUDIO_RATE // 2:]
	assert np.array_equal(audio[:, 0], audio[:, 1]) != is_stereo


@pytest.mark.parametrize("level, is_stereo", [(0.025, True), (0.015, False)])
def test_stereo_stays_while_the_pilot_is_above_2_percent(run_dsp, level, is_stereo):
	"""So that it doesn't flicker with a pilot near the limit"""
	signal, _ = broadcast(1.5, pilot_level=lambda time: np.where(time < 0.5, 0.09, level))
	audio = receive_stereo(run_dsp, signal)[AUDIO_RATE:]
	assert np.array_equal(audio[:, 0], audio[:, 1]) != is_stereo


def tone_levels(audio, frequency, step=480):
	"""Of a tone in each piece of so many samples, which hold whole turns of it"""
	wave = np.exp(-2j * np.pi * frequency * np.arange(step) / AUDIO_RATE)
	return np.array([2 * np.abs(np.mean(audio[start:start + step] * wave)) for start in range(0, len(audio), step)])


def test_stereo_begins_soon_after_the_pilot(run_dsp):
	"""The left tone is on both sides while the audio is mono, and fades out of the right one when it becomes stereo"""
	signal, _ = broadcast(1, right=None, pilot_from=0.5)
	right = receive_stereo(run_dsp, signal)[:, 1]
	levels = tone_levels(right, 1000)
	expected = 0.5 * (1 - 0.09 - 0.05)
	assert db(levels[45] / (expected / 2)) == pytest.approx(0, abs=0.2)
	gone = next(i for i in range(50, len(levels)) if levels[i] < expected / 300) * 0.01
	assert gone - 0.5 < 0.1
	# Without a click
	assert np.abs(np.diff(right[AUDIO_RATE // 4:])).max() < 0.05


@pytest.mark.parametrize("carrier_to_noise, most_errors", [(None, 0), (25, 0), (15, 0.005), (11, 0.048)])
def test_rds_bits_are_those_sent(run_dsp, carrier_to_noise, most_errors):
	"""Near the limit, the filter matched to the chips' shape avoids a third of the errors: there are 6% without it"""
	signal, sent = broadcast(6, carrier_to_noise=carrier_to_noise)
	bits = run_dsp("demodulate_rds", multiplex_of(signal), np.uint8, block=1920)
	# Where they begin, after the loops have settled
	found = bits[400:1400]
	shift = min(range(len(sent) - 1000), key=lambda s: np.count_nonzero(found != sent[s:s + 1000]))
	compared = bits[400:400 + len(sent) - shift - 10]
	errors = np.count_nonzero(compared != sent[shift:shift + len(compared)])
	assert errors <= most_errors * len(compared)


def receive_rds(run_dsp, signal, rate, offset, settings=None):
	result = run_dsp("receive_rds", signal.astype(np.complex64), np.uint8, rate=rate, offset=offset,
		settings=json.dumps(settings or {}), block=16_000)
	return json.loads(result.tobytes().decode())


@pytest.mark.parametrize("carrier_to_noise", [None, 20, 15])
def test_rds_text_is_exact(run_dsp, carrier_to_noise):
	signal, _ = broadcast(10, carrier_to_noise=carrier_to_noise)
	found = receive_rds(run_dsp, signal, CHANNEL_RATE, 0)
	assert found["programId"] == band.PROGRAM_ID
	assert found["name"] == band.STATION_NAME
	assert found["text"] == band.RADIO_TEXT
	if carrier_to_noise is None:
		# The name comes in four groups of each other one, and each has to come twice
		assert found["nameAt"] < 2
		assert found["textAt"] < 6


def decode_rds(run_dsp, bits):
	"""Each state of what the decoder found, with the bit after which it was so"""
	result = run_dsp("decode_rds", np.asarray(bits, np.uint8), np.uint8, block=1000)
	return json.loads(result.tobytes().decode())


def station(seconds, program_id=band.PROGRAM_ID, name=band.STATION_NAME, text=band.RADIO_TEXT, **options):
	return rds.station_bits(int(rds.BIT_RATE * seconds), program_id, name, text, **options)


def test_rds_never_shows_a_wrong_character(run_dsp):
	"""The check bits find most errors, and what they miss doesn't come twice the same"""
	bits = station(30)
	# A quarter of the blocks have errors
	flipped = np.random.default_rng(4).random(len(bits)) < 0.01
	states = decode_rds(run_dsp, bits ^ flipped)
	assert all(state["name"] in ("", band.STATION_NAME) for state in states)
	assert all(state["text"] in ("", band.RADIO_TEXT) for state in states)
	assert states[-1]["name"] == band.STATION_NAME
	assert states[-1]["text"] == band.RADIO_TEXT


def whole_groups(bits):
	return bits[:len(bits) // 104 * 104]


def test_rds_shows_only_what_came_twice(run_dsp):
	"""Once in a while an error turns a block into another valid one, which the check bits can't find"""
	clean = whole_groups(station(4))
	common = 10 << 5
	wrong = [
		# Another station's code, a segment of the name, and one of the text
		rds.group_bits([0x1234, common | 0, rds.NO_ALTERNATIVE_FREQUENCIES, int.from_bytes(b"IM")]),
		rds.group_bits([band.PROGRAM_ID, common | 0, rds.NO_ALTERNATIVE_FREQUENCIES, int.from_bytes(b"XX")]),
		rds.group_bits([band.PROGRAM_ID, 2 << 12 | common | 0, int.from_bytes(b"XX"), int.from_bytes(b"XX")]),
	]
	states = decode_rds(run_dsp, np.concatenate([clean] + [np.concatenate([group, clean]) for group in wrong]))
	assert all(state["programId"] in (0, band.PROGRAM_ID) for state in states)
	assert all(state["name"] in ("", band.STATION_NAME) for state in states)
	assert all(state["text"] in ("", band.RADIO_TEXT) for state in states)
	assert states[-1]["name"] == band.STATION_NAME


def test_rds_takes_the_code_of_version_b_also_from_the_third_block(run_dsp):
	bits = whole_groups(station(8, version_b=True)).copy()
	# Every first block has an error
	bits[5::104] ^= 1
	states = decode_rds(run_dsp, bits)
	assert states[-1]["programId"] == band.PROGRAM_ID
	assert states[-1]["name"] == band.STATION_NAME


def test_rds_follows_another_station(run_dsp):
	"""Also after a bit was lost on the way, which moves where the blocks begin"""
	first = station(6)
	second = station(8, program_id=0x1234, name="OTHER FM", text="Another text")
	states = decode_rds(run_dsp, np.concatenate([first[:-1], second]))
	names = [state["name"] for state in states]
	assert set(names) == {"", band.STATION_NAME, "OTHER FM"}
	assert names.index("OTHER FM") > names.index(band.STATION_NAME)
	assert states[-1]["programId"] == 0x1234
	assert states[-1]["text"] == "Another text"


def test_rds_keeps_the_text_until_the_next_one_is_complete(run_dsp):
	first = station(8)
	second = station(8, text="The second text", text_flag=1)
	states = decode_rds(run_dsp, np.concatenate([first, second]))
	texts = [state["text"] for state in states]
	assert [text for i, text in enumerate(texts) if i == 0 or text != texts[i - 1]] == \
		["", band.RADIO_TEXT, "The second text"]
	changed = next(state["bit"] for state in states if state["text"] == "The second text")
	assert changed > len(first)


def test_rds_reads_groups_of_version_b(run_dsp):
	"""Their text is only 32 characters long"""
	states = decode_rds(run_dsp, station(8, text="Short text of version B", version_b=True))
	assert states[-1]["programId"] == band.PROGRAM_ID
	assert states[-1]["name"] == band.STATION_NAME
	assert states[-1]["text"] == "Short text of version B"
