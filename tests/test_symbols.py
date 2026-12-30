# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""Compares the routines of src/dsp/ that find the frames of a signal by their markers with their reference"""
import dataclasses
import functools

import numpy as np
import pytest

from .reference import bitstream, metop_ahrpt
from .reference.metop_ahrpt import HALF_RATE
from .signals import metop_ahrpt as signals

FORMATS = {"ahrpt": (metop_ahrpt.AHRPT, bitstream.AHRPT), "lrpt": (metop_ahrpt.LRPT, bitstream.PLAIN)}
OPTIONS = metop_ahrpt.Options()
CARRIER_REACH = OPTIONS.carrier_range / HALF_RATE


@pytest.mark.parametrize("roll_off, samples_per_symbol, length", [(0.6, 2, 33), (0.6, 2.3, 45), (0.5, 4, 65),
	(0.35, 2, 41), (1.0, 8, 97)])
def test_root_raised_cosine(run_dsp, roll_off, samples_per_symbol, length):
	result = run_dsp("root_raised_cosine", b"", np.float32, roll_off=roll_off, samples_per_symbol=samples_per_symbol,
		length=length)
	t = np.arange(length) - length // 2
	expected = metop_ahrpt.root_raised_cosine(t / samples_per_symbol, roll_off) / samples_per_symbol
	assert np.allclose(result, expected, rtol=0, atol=1e-7)
	# Sent and received with it, a symbol leaves nothing at the places of the others
	if samples_per_symbol == int(samples_per_symbol):
		both = np.convolve(result, result)[length - 1::int(samples_per_symbol)] * samples_per_symbol
		assert np.allclose(both, np.r_[1, np.zeros(both.size - 1)], atol=5e-3)


@dataclasses.dataclass
class Case:
	"""markers: how many are found at least"""
	markers: int = 31
	losses: tuple = ()
	options: dict = dataclasses.field(default_factory=dict)


CASES = {
	"good": Case(),
	"weak": Case(27, options={"es_n0": 3.5}),
	"losses": Case(28, losses=((100_000, 1), (150_000, 5), (200_000, 100), (280_000, 1000), (330_000, 40_000))),
	"loss in every frame": Case(28, losses=tuple((14_000 * k + 5000, 7 * (5 * k % 13 + 1)) for k in range(30))),
	"loss of a whole period": Case(losses=((210_000, 18),)),
	"slow clock": Case(options={"clock_ppm": -100, "es_n0": 5}),
	"fast clock": Case(options={"clock_ppm": 100, "es_n0": 5}),
	"low carrier": Case(options={"offset": -245e3, "es_n0": 5}),
	"high carrier": Case(options={"offset": 245e3, "es_n0": 5}),
	"a tenth": Case(3, options={"es_n0": [-30] * 5 + [10, 10] + [-30] * 8}),
	"noise": Case(options={"es_n0": -60}),
}


@dataclasses.dataclass
class Received:
	"""x: at two samples for each symbol. y: x without its carrier, after the matched filter. places: where the frames
	begin in it, in samples."""
	x: np.ndarray
	y: np.ndarray
	places: np.ndarray
	markers: metop_ahrpt.Markers


@functools.cache
def receive(name, form_name):
	case = CASES[name]
	form, code = FORMATS[form_name]
	rng = np.random.default_rng(5)
	signal = signals.transmit(33, rng, code=code, **case.options)
	if case.losses:
		signal = signals.drop(signal, case.losses)
	per_half = signal.rate / HALF_RATE
	count = int(signal.x.size / per_half)
	x = metop_ahrpt.interpolate(signal.x, metop_ahrpt.resampling_bank(signal.rate), np.arange(count) * per_half)
	carrier = metop_ahrpt.find_carriers(x, 4, CARRIER_REACH, OPTIONS.carrier_fft)[0]
	y = metop_ahrpt.without_carrier(x, carrier)
	return Received(x, y, signals.places(signal) / per_half, metop_ahrpt.find_markers(y, form, OPTIONS))


@pytest.fixture(scope="module", params=FORMATS)
def form_name(request):
	return request.param


@pytest.fixture(scope="module", params=CASES)
def case_name(request):
	return request.param


def path_arguments(form):
	return {"frame": repr(float(form.frame)), "offsets": "|".join(repr(float(offset)) for offset in form.offsets),
		"step": form.step}


def correlate(run_dsp, routine, output_type, form, y):
	stream = np.concatenate([form.patterns.ravel(), y]).astype(np.complex64)
	patterns, length = form.patterns.shape
	return run_dsp(routine, stream, output_type, patterns=patterns, length=length,
		level=metop_ahrpt.MARKER_LEVEL).reshape(patterns, -1)


@pytest.mark.parametrize("size", [4096, 32768])
@pytest.mark.parametrize("power", [2, 4])
def test_carriers(run_dsp, case_name, size, power):
	x = receive(case_name, "ahrpt").x
	result = run_dsp("find_carriers", x, np.float64, power=power, reach=CARRIER_REACH, size=size)
	expected = metop_ahrpt.find_carriers(x, power, CARRIER_REACH, size)
	# In noise, two lines can be equally high but for rounding
	assert result == pytest.approx(expected, abs=1e-12)


@pytest.mark.parametrize("frequency", [-0.05, 0.02, 0.0501])
def test_carrier_of_bpsk(run_dsp, frequency):
	"""A line of the spectrum is 1 / 8192 of the sample rate"""
	rng = np.random.default_rng(1)
	symbols = np.repeat(rng.choice([-1, 1], 20_000), 2)
	x = symbols * np.exp(2j * np.pi * frequency * np.arange(symbols.size))
	x += rng.standard_normal(x.size) * 0.5 + 0.5j * rng.standard_normal(x.size)
	result = run_dsp("find_carriers", x.astype(np.complex64), np.float64, power=2, reach=0.06, size=4096)
	assert result[0] == pytest.approx(frequency, abs=0.6 / 8192)


def test_scores(run_dsp, case_name, form_name):
	form, received = FORMATS[form_name][0], receive(case_name, form_name)
	result = correlate(run_dsp, "score_markers", np.float32, form, received.y)
	assert np.abs(result - received.markers.score).max() < 1e-4


@pytest.mark.parametrize("length", [10, 40, 47, 48, 49, 63, 64, 65, 80, 200])
def test_scores_of_few_samples(run_dsp, form_name, length):
	"""The end is reached in every way that the vectors allow"""
	form = FORMATS[form_name][0]
	rng = np.random.default_rng(length)
	y = (rng.standard_normal(length) + 1j * rng.standard_normal(length)).astype(np.complex64)
	expected = metop_ahrpt.likelihood(metop_ahrpt.correlate(y, form.patterns))
	assert np.abs(correlate(run_dsp, "score_markers", np.float32, form, y) - expected).max() < 1e-4


def test_offsets(run_dsp, form_name):
	form, y = FORMATS[form_name][0], receive("weak", form_name).y[:40_000]
	result = correlate(run_dsp, "find_marker_offsets", np.float64, form, y)
	power = np.abs(metop_ahrpt.correlate(y, form.patterns)) ** 2
	places = np.arange(1, y.size - 1)
	for shift, offsets in enumerate(result):
		# The curve of the parabola is known less well where it is nearly flat
		curve = np.abs(power[shift, places - 1] - 2 * power[shift, places] + power[shift, places + 1])
		expected = metop_ahrpt.refine(power, shift, places)
		assert np.abs(offsets - expected)[curve > 0.1].max() < 1e-3


def test_path(run_dsp, case_name, form_name):
	"""The same places, one by one"""
	form, markers = FORMATS[form_name][0], receive(case_name, form_name).markers
	pattern, at, place, score = run_dsp("find_marker_path", markers.score, np.float64,
		**path_arguments(form)).reshape(-1, 4).T
	assert np.array_equal(pattern, markers.shift)
	assert np.array_equal(at, markers.at)
	assert np.array_equal(score, markers.evidence)
	assert place == pytest.approx(at + form.offsets[markers.shift], abs=1e-6)


def test_path_in_random_scores(run_dsp, form_name):
	"""Every way that a path can go on, and equal scores"""
	form = FORMATS[form_name][0]
	rng = np.random.default_rng(6)
	for highest in (3, 40):
		score = rng.integers(-highest, highest + 1, (len(form.offsets), 200_001)).astype(np.float32)
		result = run_dsp("find_marker_path", score, np.float64, **path_arguments(form)).reshape(-1, 4)
		shift, at = metop_ahrpt.best_path(score, form.offsets, form.step, form.frame, OPTIONS.slide_cost,
			OPTIONS.jump_cost).T
		assert np.array_equal(result[:, 0], shift)
		assert np.array_equal(result[:, 1], np.clip(at, 1, score.shape[1] - 2))


def find_stretches(run_dsp, form, shift, places, evidence):
	rows = np.column_stack([shift, places, evidence]).astype(np.float64)
	return run_dsp("find_marker_stretches", rows, np.float64, **path_arguments(form)).reshape(-1, 6)


def test_stretches(run_dsp, case_name, form_name):
	form, received = FORMATS[form_name][0], receive(case_name, form_name)
	markers = received.markers
	result = find_stretches(run_dsp, form, markers.shift, markers.places, markers.evidence)
	expected = [(run.first, run.last, run.lane, run.place, run.pace, run.evidence) for run in markers.runs]
	assert result == pytest.approx(np.array(expected).reshape(-1, 6), abs=1e-5)
	if case_name == "noise":
		return
	# They agree with what was sent, not only with the reference
	found = 0
	for first, last, _, place, pace, _ in result:
		clear = [k for k in range(int(first), int(last) + 1) if markers.evidence[k] > 4]
		is_right = [np.abs(received.places - (place + k * pace)).min() < 0.35 for k in clear]
		found += sum(is_right)
		assert all(is_right) or last == first  # other data can look like a marker or two, but not in a row
	assert found >= CASES[case_name].markers


def test_stretches_of_random_markers(run_dsp, form_name):
	"""Rows of markers with breaks, wrong places and wrong patterns, of any length"""
	form = FORMATS[form_name][0]
	rng = np.random.default_rng(7)
	lanes = len(form.offsets)
	for count in [0, 1, 2, 3, 5, *rng.integers(6, 34, 60)]:
		k = np.arange(count)
		breaks = rng.random(count) < rng.choice([0, 0.05, 0.3])
		places = 50 + k * form.frame * (1 + rng.uniform(-1e-4, 1e-4)) + np.cumsum(breaks * rng.normal(0, 30, count))
		places += rng.normal(0, rng.choice([0.05, 0.2, 0.5]), count)
		shift = (rng.integers(lanes) + form.step * k + np.cumsum(breaks * rng.integers(0, lanes, count))) % lanes
		wrong = rng.random(count) < 0.1
		places[wrong] += rng.uniform(-9000, 9000, wrong.sum())
		shift[wrong] = rng.integers(0, lanes, wrong.sum())
		evidence = np.where(wrong, rng.uniform(-3, 8, count), rng.uniform(1, 14, count)).astype(np.float32)
		result = find_stretches(run_dsp, form, shift, places, evidence)
		expected = metop_ahrpt.find_runs(shift, places, evidence, form, OPTIONS.break_cost) if count else []
		expected = np.array([(run.first, run.last, run.lane, run.place, run.pace, run.evidence) for run in expected])
		assert result == pytest.approx(expected.reshape(-1, 6), abs=1e-5)
