# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""The whole decoder of Metop's AHRPT: how many frames it gets from synthetic signals, and from a recorded pass. Docs:
docs/ahrpt-postmortem.md"""
import dataclasses
import functools
import os
from concurrent.futures import ThreadPoolExecutor

import numpy as np
import pytest

from .conftest import ROOT
from .reference import metop_ahrpt
from .signals import metop_ahrpt as signals

FRAME = np.dtype([("seconds", "f8"), ("is_good", "i4"), ("lost_before", "i4"), ("pattern", "i4"),
	("corrected", "i4", 4), ("wrong_bits", "i4"), ("received_bits", "i4"), ("bytes", "u1", 1024)])
WINDOW = np.dtype([("has_signal", "f4"), ("snr", "f4"), ("pace", "f4"), ("symbols", "i2", (512, 2))])
FRAME_RATE = 3.5e6 / 8192

ROUNDS = 6
FRAMES = 96  # in each round
RATE = 6e6
FRAME_SAMPLES = RATE / FRAME_RATE

PASS_FILE = ROOT / "test-recordings" / "2026-05-09_09-00-24_6000000SPS_1701300000Hz.cs8"


@dataclasses.dataclass
class Case:
	"""least: the share of the frames that has to arrive. every: the frames between two losses, on average. counts: the
	samples that are lost in each. rate: at which the decoder gets the signal, or None for that of the signal."""
	least: float
	signal: dict
	every: int = 0
	counts: tuple = ()
	rate: float | None = None


CASES = {
	"4.5 dB": Case(0.97, {"es_n0": 4.5}),
	"5 dB": Case(0.995, {"es_n0": 5}),
	"1, 5 or 100 samples lost": Case(0.97, {"es_n0": 10}, 8, (1, 5, 100)),
	"1000 samples lost": Case(0.96, {"es_n0": 10}, 8, (1000,)),
	"4.5 dB, 100 samples lost": Case(0.93, {"es_n0": 4.5}, 8, (100,)),
	"4.5 dB, 1 or 2 samples lost": Case(0.95, {"es_n0": 4.5}, 8, (1, 2)),
	"RTL-SDR at 2.88 MS/s, 5 dB": Case(0.99, {"es_n0": 5, "span": "rtl-2.88", "offset": 5e3}, rate=2.88e6),
	"RTL-SDR at 2.4 MS/s, 5.5 dB": Case(0.99, {"es_n0": 5.5, "span": "rtl-2.4", "offset": 5e3}, rate=2.4e6),
	"RTL-SDR at 2.4 MS/s, 100 kHz beside, 7 dB":
		Case(0.99, {"es_n0": 7, "span": "rtl-2.4", "offset": 100e3}, rate=2.4e6),
	"100 ppm too fast": Case(0.99, {"es_n0": 5, "clock_ppm": 100, "offset": 170e3}),
	"100 ppm too slow": Case(0.99, {"es_n0": 5, "clock_ppm": -100, "offset": -170e3}),
	"phase noise": Case(0.99, {"es_n0": 6, "linewidth": 30}),
}


def send(case, number):
	rng = np.random.default_rng([number, 20])
	signal = signals.transmit(FRAMES, rng, RATE, **case.signal)
	if case.every:
		losses = signals.random_losses(signal.x.size, FRAME_SAMPLES * case.every, case.counts, rng)
		signal = signals.drop(signal, losses)
	if case.rate:
		signal.x, signal.rate = signals.resample_exactly(signal.x, signal.rate, case.rate), case.rate
	return signal


def in_parallel(function, items, jobs=8):
	with ThreadPoolExecutor(jobs) as executor:
		return list(executor.map(function, items))


@pytest.fixture(scope="module")
def decode(run_dsp):
	"""All frames of a signal, also those that failed. offset: how far the carrier is thought to be from the centre."""
	def run(x, rate, offset=0):
		return run_dsp("decode_metop_ahrpt", x.astype(np.complex64), FRAME, rate=rate, offset=offset)
	return run


@pytest.fixture(scope="module")
def measure(run_dsp):
	def run(x, rate, offset=0):
		return run_dsp("measure_metop_ahrpt", x.astype(np.complex64), WINDOW, rate=rate, offset=offset)
	return run


def check_frames(decode, signal):
	"""Which of the sent frames arrived. Everything that is said about them has to be right."""
	frames = decode(signal.x, signal.rate)
	assert np.all(np.diff(frames["seconds"]) >= 0)
	good = frames[frames["is_good"] == 1]
	arrived, wrong = signals.score(signal, good["bytes"])
	assert wrong == 0
	assert arrived.sum() == len(good)  # none of them twice
	numbers = {frame.tobytes(): i for i, frame in enumerate(signal.frames)}
	number = np.array([numbers[frame.tobytes()] for frame in good["bytes"]])
	assert np.all(np.diff(number) > 0)
	assert np.array_equal(good["pattern"], 2 * number % 3)
	assert np.array_equal(good["lost_before"][1:], np.diff(number) - 1)
	# In samples at two for each symbol. At the ends of the signal and beside a loss, a place is less certain.
	error = (good["seconds"] - signals.places(signal)[number] / signal.rate) * 14e6 / 3
	delay = np.median(error)  # of the filters before the decoder
	assert 0 < delay < 60
	error -= delay
	assert np.mean(np.abs(error) < 0.5) > (0.8 if signal.kept is not None else 0.97)
	assert np.all((good["corrected"] >= 0) & (good["corrected"] <= 32))
	assert np.all((frames["corrected"][frames["is_good"] == 0] >= -1))
	return arrived


@pytest.mark.parametrize("name", CASES)
def test_frames_arrive(decode, name):
	case = CASES[name]
	sent = [send(case, number) for number in range(ROUNDS)]
	arrived = in_parallel(lambda signal: check_frames(decode, signal), sent)
	# The last one has no marker after it
	assert np.mean([share[:-1] for share in arrived]) >= case.least


def test_fades(decode):
	"""As many frames as the reference gets, when most of them are close to what is possible"""
	fade = 4.5 + 3.5 * np.cos(np.linspace(0, 4 * np.pi, 200))
	case = Case(0, {"es_n0": fade}, 8, (100,))
	sent = [send(case, number) for number in range(ROUNDS)]
	arrived = in_parallel(lambda signal: check_frames(decode, signal), sent)
	expected = [signals.score(signal, [frame.data for frame in metop_ahrpt.receive(signal.x, signal.rate)
		if frame.data is not None])[0] for signal in sent]
	assert 0.3 < np.mean(expected) < 0.9
	assert np.mean(arrived) >= np.mean(expected) - 0.015


@pytest.mark.parametrize("level", [10, 100])
def test_impulses(decode, level):
	"""Single samples, so many times as strong as the signal. They may cost bits, but no frames."""
	def check(signal):
		signal.x[30_000::200_000] += level * np.sqrt(np.mean(np.abs(signal.x) ** 2))
		return check_frames(decode, signal)[:-1]
	sent = [send(Case(0, {"es_n0": 5}), number) for number in range(3)]
	assert np.mean(in_parallel(check, sent)) > 0.99


@pytest.mark.parametrize("level", [-12, -3])
def test_spur(decode, level):
	"""A carrier inside the signal, with so many dB of its power"""
	def check(signal):
		power = np.mean(np.abs(signal.x) ** 2) / (1 + RATE / signals.SYMBOL_RATE / 10 ** 0.7)  # without the noise
		turns = np.exp(2j * np.pi * -60e3 / RATE * np.arange(signal.x.size))
		signal.x += (np.sqrt(power) * 10 ** (level / 20) * turns).astype(np.complex64)
		return check_frames(decode, signal)[:-1]
	sent = [send(Case(0, {"es_n0": 7}), number) for number in range(3)]
	assert np.mean(in_parallel(check, sent)) > 0.98


def test_no_frames_without_a_signal(decode, measure):
	rng = np.random.default_rng(4)
	size = 12_000_000

	def noise(number):
		rng = np.random.default_rng([4, number])
		return (rng.standard_normal(size, np.float32) + 1j * rng.standard_normal(size, np.float32)) * 0.2

	carrier = np.exp(2j * np.pi * 31e3 / RATE * np.arange(size)) + noise(100) * 0.05
	impulses = noise(101) * 0.05
	impulses[200_000::600_000] += 0.3 + 0.15j
	impulses[200_001::600_000] += 0.3 + 0.15j
	others = [np.zeros(size), np.full(size, 0.5), carrier, impulses]

	def check(x):
		windows = measure(x, RATE)
		assert len(windows) >= size / RATE * FRAME_RATE / 27  # new frames in each
		return windows["has_signal"].sum()
	# Half a minute of noise for the frames, and another half for the windows
	results = in_parallel(lambda number: len(decode(noise(number), RATE)), range(15))
	results += in_parallel(lambda number: check(noise(number)), range(15, 30))
	results += in_parallel(lambda x: len(decode(x, RATE)) + check(x), others)
	assert np.all(np.array(results) == 0)


@functools.cache
def signal_at(es_n0):
	return signals.transmit(300, np.random.default_rng(int(es_n0 * 10)), RATE, es_n0=es_n0)


@pytest.mark.parametrize("es_n0", [4, 6, 8, 10, 13, 16])
def test_snr(measure, es_n0):
	windows = measure(signal_at(es_n0).x, RATE)
	full = windows[1:-3]  # the others are partly silent
	assert len(full) >= 7
	assert np.all(full["has_signal"] == 1)
	# A window has only its 33 markers to measure it by
	assert full["snr"] == pytest.approx(es_n0, abs=1)
	assert full["snr"].mean() == pytest.approx(es_n0, abs=0.25)


def test_pace_and_symbols(measure):
	windows = measure(signal_at(16).x, RATE)[1:-3]
	assert windows["pace"] == pytest.approx(32768 / 3 / (1 + 5e-6), abs=0.02)
	symbols = windows["symbols"].reshape(-1, 2) / 8192
	assert np.abs(symbols).mean() == pytest.approx(1, abs=0.03)
	assert np.abs(np.abs(symbols) - 1).max() < 1
	# All four are sent equally often
	quadrant = (symbols[:, 0] > 0) * 2 + (symbols[:, 1] > 0)
	assert np.bincount(quadrant, minlength=4) / len(symbols) == pytest.approx(0.25, abs=0.06)


@pytest.mark.skipif(not PASS_FILE.with_suffix(".reference.cadu").exists(), reason="the recording isn't there")
@pytest.mark.skipif(bool(os.environ.get("IMSDR_SANITIZER")), reason="it would take a quarter of an hour")
def test_recorded_pass(run_dsp):
	"""Metop-C from the HackRF, in pieces that overlap, against what the prototype got from it"""
	pieces, overlap = 48, int(0.3 * RATE)
	size = PASS_FILE.stat().st_size // 2

	def run(number):
		first = max(0, size * number // pieces - overlap)
		end = min(size, size * (number + 1) // pieces + overlap)
		frames = run_dsp("decode_metop_ahrpt", b"", FRAME, rate=RATE, offset=0, file=PASS_FILE, first=first,
			count=end - first)
		good = frames[frames["is_good"] == 1]
		return list(zip((good["seconds"] + first / RATE).tolist(), map(bytes, good["bytes"])))
	found = {}
	for piece in in_parallel(run, range(pieces), 14):
		for seconds, frame in piece:
			found.setdefault(frame, seconds)
	reference = np.fromfile(PASS_FILE.with_suffix(".reference.cadu"), np.uint8).reshape(-1, 1024)
	reference = [bytes(frame) for frame in reference]
	assert len(found) >= 0.9995 * len(reference)
	assert {(frame[4] & 0x3F) << 2 | frame[5] >> 6 for frame in found} == {13}

	# While the signal is good, none is missing
	first, last = 33, 800
	seconds = np.array(sorted(found.values()))
	inside = seconds[(seconds >= first) & (seconds < last)]
	assert np.abs(np.diff(inside) * FRAME_RATE - 1).max() < 0.1
	assert abs(len(inside) - (last - first) * FRAME_RATE) < 40
	known = np.array([found.get(frame, np.nan) for frame in reference])
	good = slice(np.flatnonzero(known > 32)[0], np.flatnonzero(known < last)[-1] + 1)
	assert not np.any(np.isnan(known[good]))
