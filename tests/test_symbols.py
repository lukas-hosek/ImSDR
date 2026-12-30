# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""Compares the routines of src/dsp/ that find the frames of a signal by their markers, and that make symbols of them,
with their reference"""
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
	carriers = metop_ahrpt.find_carriers(x, 4, CARRIER_REACH, OPTIONS.carrier_fft)
	y = metop_ahrpt.without_carrier(x, carriers[0] if carriers else 0)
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


@pytest.mark.parametrize("size", [2048, 4096])
@pytest.mark.parametrize("power", [2, 4])
def test_carriers(run_dsp, case_name, size, power):
	x = receive(case_name, "ahrpt").x
	result = run_dsp("find_carriers", x, np.float64, power=power, reach=CARRIER_REACH, size=size)
	expected = metop_ahrpt.find_carriers(x, power, CARRIER_REACH, size)
	if case_name == "noise" or power == 4:
		assert (len(expected) > 0) == (case_name != "noise")
	assert result == pytest.approx(expected, abs=1e-8)


@pytest.mark.parametrize("level", [1e-7, 1e5])
def test_carrier_at_any_level(run_dsp, level):
	x = receive("good", "ahrpt").x
	expected = metop_ahrpt.find_carriers(x, 4, CARRIER_REACH, 4096)
	result = run_dsp("find_carriers", (x * level).astype(np.complex64), np.float64, power=4, reach=CARRIER_REACH,
		size=4096)
	assert result[0] == pytest.approx(expected[0], abs=1e-8)


@pytest.mark.parametrize("level", [20, 200])
def test_carrier_beside_impulses(run_dsp, level):
	"""Single samples, so many times as strong as the signal"""
	clean = receive("good", "ahrpt").x
	x = clean.copy()
	x[10_000::100_000] += level * np.sqrt(np.mean(np.abs(x) ** 2))
	result = run_dsp("find_carriers", x, np.float64, power=4, reach=CARRIER_REACH, size=4096)
	assert result == pytest.approx(metop_ahrpt.find_carriers(x, 4, CARRIER_REACH, 4096), abs=1e-8)
	assert result[0] == pytest.approx(metop_ahrpt.find_carriers(clean, 4, CARRIER_REACH, 4096)[0], abs=0.1 / 8192 / 4)


@pytest.mark.parametrize("frequency", [-0.05, 0.02, 0.0501])
def test_carrier_of_bpsk(run_dsp, frequency):
	"""A line of the spectrum is 1 / 8192 of the sample rate"""
	rng = np.random.default_rng(1)
	symbols = np.repeat(rng.choice([-1, 1], 20_000), 2)
	x = symbols * np.exp(2j * np.pi * frequency * np.arange(symbols.size))
	x += rng.standard_normal(x.size) * 0.5 + 0.5j * rng.standard_normal(x.size)
	result = run_dsp("find_carriers", x.astype(np.complex64), np.float64, power=2, reach=0.06, size=2048)
	assert result[0] == pytest.approx(frequency, abs=0.6 / 8192)


# In nats. The decoder calculates with integers, and with a polynomial for the likelihood. A marker has about 12.
SCORE_ERROR = 0.1


def test_scores(run_dsp, case_name, form_name):
	form, received = FORMATS[form_name][0], receive(case_name, form_name)
	result = correlate(run_dsp, "score_markers", np.float32, form, received.y)
	assert np.abs(result - received.markers.score).max() < SCORE_ERROR


@pytest.mark.parametrize("length", [10, 40, 47, 48, 49, 63, 64, 65, 80, 200])
def test_scores_of_few_samples(run_dsp, form_name, length):
	"""The end is reached in every way that the vectors allow"""
	form = FORMATS[form_name][0]
	rng = np.random.default_rng(length)
	y = (rng.standard_normal(length) + 1j * rng.standard_normal(length)).astype(np.complex64)
	expected = metop_ahrpt.likelihood(metop_ahrpt.correlate(y, form.patterns))
	assert np.abs(correlate(run_dsp, "score_markers", np.float32, form, y) - expected).max() < SCORE_ERROR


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
		assert all(is_right) or len(clear) < 3  # other data can look like a marker or two in a row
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


def test_stretches_when_whole_frames_are_missing(run_dsp):
	"""All markers are on one line then, and only the puncturing shows that frames are missing"""
	form = FORMATS["ahrpt"][0]
	k = np.arange(32)
	places = 50 + k * form.frame + np.random.default_rng(1).normal(0, 0.1, k.size)
	shift = (form.step * k + (k >= 5) + (k >= 20)) % len(form.offsets)
	result = find_stretches(run_dsp, form, shift, places, np.full(k.size, 10.0))
	assert result[:, :3].tolist() == [[0, 4, 0], [5, 19, 1], [20, 31, 2]]


# From the signal to its symbols

SYMBOL_CASES = {
	"full span": {"es_n0": 8},
	"weak": {"es_n0": 4},
	"RTL-SDR at 2.88 MS/s": {"es_n0": 8, "span": "rtl-2.88", "offset": 5e3},
	"RTL-SDR at 2.4 MS/s": {"es_n0": 8, "span": "rtl-2.4", "offset": 5e3},
	"phase noise": {"es_n0": 8, "linewidth": 30},
}


@dataclasses.dataclass
class Window:
	"""gathered: the stretches of the signal on its timing, two samples for each symbol"""
	window: metop_ahrpt.Window
	gathered: list


@functools.cache
def receive_window(name):
	signal = signals.transmit(33, np.random.default_rng(8), **SYMBOL_CASES[name])
	at = signal.x.size // 2
	signal = signals.drop(signal, [(at, 50)])
	window = metop_ahrpt.Window(signal.x, signal.rate, OPTIONS)
	return Window(window, [window.halves(run, run.first, run.last) for run in window.runs if run.last > run.first])


@pytest.fixture(scope="module", params=SYMBOL_CASES)
def symbol_case(request):
	return request.param


@pytest.mark.parametrize("first, step, count", [(0, 1, 5000), (1000.3, 1, 4), (7, 1.00012, 5000),
	(-20.7, 0.99988, 5003), (4000.99999, 0.7, 2000), (4990.05, -1.3, 4000)])
@pytest.mark.parametrize("length", [16, 24])
def test_interpolator(run_dsp, first, step, count, length):
	rng = np.random.default_rng(1)
	x = (rng.standard_normal(5000) + 1j * rng.standard_normal(5000)).astype(np.complex64)
	result = run_dsp("interpolate", x, np.complex64, length=length, first=first, step=step, count=count)
	bank = metop_ahrpt.filter_bank(0.5, 0.5, length // 2)
	assert np.allclose(result, metop_ahrpt.interpolate(x, bank, first + np.arange(count) * step), rtol=0, atol=2e-5)


@pytest.mark.parametrize("length", [16, 32])
def test_interpolator_between_samples(run_dsp, length):
	"""A signal that is in the passband has the values that it really has there"""
	places = 100.123 + np.arange(1000) * 1.0001
	for frequency in (0.05, 0.5 - 2.5 / length):
		x = np.exp(2j * np.pi * frequency * np.arange(1200)).astype(np.complex64)
		result = run_dsp("interpolate", x, np.complex64, length=length, first=100.123, step=1.0001, count=1000)
		error = np.abs(result - np.exp(2j * np.pi * frequency * places)).max()
		assert error < 0.5 / 256 * 2 * np.pi * frequency + 3e-4  # the nearest of 256 filters


def check_decisions(decided, expected, steady):
	"""Where a symbol lies on the line between two decisions, both are right"""
	is_clear = np.minimum(np.abs(steady.real), np.abs(steady.imag)) > 1e-4
	assert np.mean(is_clear) > 0.99
	assert np.abs(decided - expected)[is_clear].max() < 1e-4


def test_phase(run_dsp, symbol_case):
	received = receive_window(symbol_case)
	for half in received.gathered:
		y = metop_ahrpt.equalize(half, received.window.taps)
		for sides in ((1, 1), (1, 0), (0, 1)):
			steady, decided = run_dsp("track_phase", y, np.complex64, power=4, block=64, reach=4, before=sides[0],
				after=sides[1]).reshape(2, -1)
			phase = metop_ahrpt.measure_phase(y, 64, 4, sides)
			expected = y * np.exp(-1j * phase)
			assert np.abs(steady - expected).max() < 1e-4
			check_decisions(decided, metop_ahrpt.decide(y, phase), expected)


@pytest.mark.parametrize("power", [2, 4])
@pytest.mark.parametrize("block, reach", [(64, 4), (32, 0), (128, 2)])
@pytest.mark.parametrize("count", [3, 63, 64, 130, 20_001])
def test_phase_of_known_symbols(run_dsp, power, block, reach, count):
	"""BPSK and QPSK with a carrier that is off and drifts, over many turns"""
	rng = np.random.default_rng(power)
	symbols = rng.choice([-1, 1], count) + (1j * rng.choice([-1, 1], count) if power == 4 else 0)
	n = np.arange(count)
	phase = 0.4 + 3e-4 * n + 1e-8 * n ** 2
	noise = 0.1 * (rng.standard_normal(count) + 1j * rng.standard_normal(count))
	y = (symbols * np.exp(1j * phase) + noise).astype(np.complex64)
	steady, *decided = run_dsp("track_phase", y, np.complex64, power=power, block=block, reach=reach, before=1,
		after=1).reshape(-1, count)
	phase = metop_ahrpt.measure_phase(y, block, reach, power=power) if count >= block else np.zeros(count)
	expected = y * np.exp(-1j * phase)
	assert np.allclose(steady, expected, atol=1e-4)
	if power == 4:
		check_decisions(decided[0], metop_ahrpt.decide(y, phase), expected)
	if count < block:
		return
	# All decisions are right, but for a turn that is the same for all
	turns = np.round(np.angle(steady * np.conj(symbols)) / (2 * np.pi / power)) % power
	assert np.all(turns == turns[0])


@pytest.mark.parametrize("count, reach", [(1, 1), (10, 3), (16, 1), (33, 1), (4097, 7), (50_000, 85)])
def test_power(run_dsp, count, reach):
	"""A signal that fades, with silence inside"""
	rng = np.random.default_rng(count)
	x = rng.standard_normal(count) + 1j * rng.standard_normal(count)
	x *= 10 ** (3 * np.sin(np.linspace(0, 10, count)))
	x[count // 2:count // 2 + 48 * reach] = 0
	x = x.astype(np.complex64)
	result = run_dsp("normalize_power", x, np.complex64, reach=reach)
	assert np.all(result[x == 0] == 0)
	assert np.allclose(result, metop_ahrpt.normalize_power(x, reach), rtol=1e-4, atol=1e-6)


def learn(run_dsp, gathered, wanted, reach=OPTIONS.equalizer):
	"""The symbols of all signals without and with the filter"""
	return run_dsp("equalize_symbols", np.concatenate([*gathered, *wanted]).astype(np.complex64), np.complex64,
		sizes="|".join(str(half.size) for half in gathered), reach=reach).reshape(2, -1)


def test_equalizer(run_dsp, symbol_case):
	"""The filter from the last round of learning, which begins with that of the round before"""
	received = receive_window(symbol_case)
	_, blocks = metop_ahrpt.learning_blocks(received.gathered, OPTIONS)
	equalized = [metop_ahrpt.equalize(half, received.window.rough_taps) for half in blocks]
	wanted = [metop_ahrpt.decide(y, metop_ahrpt.measure_phase(y, 64, 4)) for y in equalized]
	plain, result = learn(run_dsp, blocks, wanted)
	assert np.allclose(plain, np.concatenate([half[::2] for half in blocks]), rtol=0, atol=1e-6)
	expected = np.concatenate([metop_ahrpt.equalize(half, received.window.taps) for half in blocks])
	assert np.abs(result - expected).max() < 1e-3

	def error(y):
		"""How far the symbols are from those that are wanted, compared with these"""
		wanted_symbols = np.concatenate(wanted)
		gain = np.vdot(y, wanted_symbols) / np.vdot(y, y)
		return np.mean(np.abs(gain * y - wanted_symbols) ** 2) / 2
	if symbol_case.startswith("RTL-SDR"):
		assert error(result) < 0.92 * error(plain)
	else:
		# With a full span, there is nothing to correct
		assert error(result) > 0.97 * error(plain)
		gain = np.vdot(plain, result) / np.vdot(plain, plain)
		assert np.mean(np.abs(result - gain * plain) ** 2) < 0.02


@pytest.mark.parametrize("reach", [1, 3, 6, 8])
def test_equalizer_of_known_channel(run_dsp, reach):
	"""Other lengths, signals that are too short to learn from, and wanted symbols that aren't QPSK"""
	rng = np.random.default_rng(reach)
	gathered, wanted = [], []
	for size in (4000, 4 * reach, 4 * reach + 8, 2204, 10_000):
		half = rng.standard_normal(size) + 1j * rng.standard_normal(size)
		gathered.append(half.astype(np.complex64))
		channel = rng.standard_normal(3) + 1j * rng.standard_normal(3) if not wanted else channel
		wanted.append(np.convolve(half, channel, mode="same")[::2].astype(np.complex64))
	_, result = learn(run_dsp, gathered, wanted, reach)
	assert np.abs(result - np.concatenate(wanted)).max() < 0.02
