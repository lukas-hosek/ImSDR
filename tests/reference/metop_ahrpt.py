# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""Reference for src/modules/demods/metop_ahrpt/ and for what it uses of src/dsp/: a receiver for Metop's AHRPT without
loops and without a lock.

The sync marker of each frame, coded, always gives the same 17 symbols. They are found before anything is decoded, and
tell everything about the frame between two of them: its position, its phase, the place in the puncturing, and how many
samples are missing. The signal is worked off in windows of some 30 frames, and each begins from nothing. So there is no
state that a fade or a lost sample could spoil.

	.venv/bin/python -m tests.reference.metop_ahrpt RECORDING.cs8 [--start 60] [--seconds 10] [--output FILE.cadu]

Places count half symbols at the nominal symbol rate, from the start of the window. Two samples for each symbol are all
that is left of the signal after the first step.
"""
import argparse
import dataclasses

import numba
import numpy as np
from scipy.special import i0e

from . import bitstream

SYMBOL_RATE = 7e6 / 3
ROLL_OFF = 0.6
HALF_RATE = 2 * SYMBOL_RATE
FRAME_BITS = bitstream.CADU_BITS
VERSION = 1  # the first two bits after the marker, in every frame of this format


# The markers of a format, and where they can be

@dataclasses.dataclass(frozen=True)
class Format:
	"""patterns: for each place in the puncturing where a frame can begin, the symbols of the coded marker that don't
	depend on the bits before it, from the first symbol of the period on. offsets: how far from there the frame begins,
	in half symbols. step: the frame after one of pattern k has pattern k + step. frame: its length, in half symbols."""
	patterns: np.ndarray
	offsets: np.ndarray
	step: int
	frame: float


def make_format(code):
	"""Of frames of 1024 bytes in QPSK, whose I and Q take the bits in turns."""
	period, per_bit = len(code.places), code.sent_bits / len(code.places)  # half symbols
	patterns = np.zeros((period, int(np.ceil((period + 31) / period)) * code.sent_bits // 2), np.complex64)
	for shift in range(period):
		for t in range(6, 32):
			for sign, place in zip(bitstream.MARKER_SIGNS[:, t], code.places[(shift + t) % period]):
				if place >= 0:
					at = (shift + t) // period * code.sent_bits + place
					patterns[shift, at // 2] += sign * 1j ** (at % 2)
	return Format(patterns, np.arange(period) * per_bit, FRAME_BITS % period, FRAME_BITS * per_bit)


AHRPT = make_format(bitstream.AHRPT)
LRPT = make_format(bitstream.PLAIN)
FRAME = AHRPT.frame
BIT = 4 / 3  # half symbols
PATTERNS = AHRPT.patterns


@dataclasses.dataclass
class Options:
	window: int = 32  # frames
	margin: int = 4  # frames at both ends of a window that only help with those between them
	carrier_range: float = 250e3  # Hz on each side
	carrier_fft: int = 4096  # at half the rate
	jump_cost: float = 14  # nats: samples are lost once in some dozen frames, and the marker is at any of 32768 places
	slide_cost: float = 3  # nats
	break_cost: float = 10  # in units of the variance of a marker's place
	phase_block: int = 64  # symbols
	phase_reach: int = 4  # blocks on each side that count for the phase of one
	equalizer: int = 6  # symbols on each side, 0 for none
	equalizer_rounds: int = 3  # on a quarter of the signal, before the last one on half of it
	equalizer_block: int = 1024  # symbols that it learns from in a row
	equalizer_least: int = 32768  # symbols in the first rounds, if there are so many
	cuts: int = 32  # bytes between the places where a break is tried, if it can't be seen
	rounds: int = bitstream.ROUNDS  # of decoding again with the codewords that are solved already


# Filters

def root_raised_cosine(t, roll_off):
	"""The pulse at the times t, in symbols."""
	t = np.where(np.abs(t) < 1e-6, 1e-6, t)
	x = 4 * roll_off * t
	singular = np.abs(np.abs(x) - 1) < 1e-5
	with np.errstate(divide="ignore", invalid="ignore"):
		pulse = (np.sin(np.pi * t * (1 - roll_off)) + x * np.cos(np.pi * t * (1 + roll_off))) \
			/ (np.pi * t * (1 - x * x))
	angle = np.pi / 4 / roll_off
	limit = roll_off / np.sqrt(2) * ((1 + 2 / np.pi) * np.sin(angle) + (1 - 2 / np.pi) * np.cos(angle))
	return np.where(singular, limit, pulse)


def _windowed_sinc(t, passband, stopband, reach):
	"""A low-pass filter at the times t in samples. passband, stopband: as shares of the sample rate."""
	cutoff = passband + stopband
	beta = 0.1102 * (80 - 8.7)  # Kaiser's formula for a stopband of 80 dB
	return cutoff * np.sinc(cutoff * t) * np.i0(beta * np.sqrt(np.maximum(0, 1 - (t / reach) ** 2))) / np.i0(beta)


def filter_bank(passband, stopband, reach, steps=256):
	"""The filter for positions between two samples, in steps."""
	taps = np.arange(-reach + 1, reach + 1)
	return np.array([_windowed_sinc(taps - f / steps, passband, stopband, reach) for f in range(steps + 1)], np.float32)


@numba.njit(parallel=True, fastmath=True, cache=True)
def interpolate(x, bank, positions):
	"""x at any positions. Outside of it is 0."""
	reach, steps = bank.shape[1] // 2, bank.shape[0] - 1
	out = np.zeros(positions.size, np.complex64)
	for n in numba.prange(positions.size):
		first = int(np.floor(positions[n]))
		taps = bank[int((positions[n] - first) * steps + 0.5)]
		first -= reach - 1
		if first < 0 or first + 2 * reach > x.size:
			continue
		real = imaginary = np.float32(0)
		for k in range(2 * reach):
			real += x[first + k].real * taps[k]
			imaginary += x[first + k].imag * taps[k]
		out[n] = real + 1j * imaginary
	return out


def resampling_bank(rate):
	"""Keeps the whole signal, or as much of it as a narrower span has."""
	passband = min(1.95e6, 0.46 * rate)
	stopband = min(rate, HALF_RATE) - passband
	reach = int(np.ceil(5.1 * rate / (stopband - passband) / 2))
	return filter_bank(passband / rate, stopband / rate, reach)


MATCHED = (root_raised_cosine(np.arange(-10, 11) / 2, ROLL_OFF) / 2).astype(np.float32)
BETWEEN = filter_bank(0.41, 0.59, 8)


# Carrier

def peak_offset(powers):
	"""Where the top of a parabola through the logarithms of three powers is, from the middle one"""
	if min(powers) <= 0:
		return 0
	before, there, after = np.log(powers.astype(np.float64))
	curve = before - 2 * there + after
	return (before - after) / 2 / curve if curve < 0 else 0


def find_carriers(x, power, reach, size, count=3):
	"""Where the carrier may be, as shares of the sample rate, the best guess first. The signal to a power has a line at
	so many times its frequency, but so does a spur. The sum of short spectra also finds a signal that is there for only
	a part of the window. In noise, no line has much more than the median. reach: how far from 0 it is searched. size: of
	the spectra, at half the rate."""
	x = x / np.sqrt(np.mean(np.abs(x) ** 2))
	x = x / np.maximum(np.abs(x) / 3, 1)  # so that an impulse doesn't raise all lines
	near, far = 0.31329966, -0.09104062  # half a band, with the least error up to 0.215 of the rate
	halved = np.convolve(x ** power, [far, 0, near, 0.5, near, 0, far], "valid")[::2]
	shape = np.hanning(size + 1)[:-1].astype(np.float32)
	spectrum = np.zeros(size, np.float32)
	for start in range(0, halved.size - size + 1, 3 * size // 4):
		spectrum += np.abs(np.fft.fft(halved[start:start + size] * shape)) ** 2
	line = np.fft.fftfreq(size, 1 / size).astype(int)
	is_near = np.abs(line) <= 2 * power * reach * size
	least = 3 * np.median(spectrum[is_near])
	spectrum[~is_near] = 0
	found = []
	while len(found) < count and spectrum.max() > least:
		peak = int(np.argmax(spectrum))
		found.append((line[peak] + peak_offset(spectrum[[peak - 1, peak, (peak + 1) % size]])) / size / 2 / power)
		spectrum[np.abs(line - line[peak]) < 3] = 0
	return found


# The markers

MARKER_LEVEL = 3.5  # the correlation of one in a weak signal, where that of other data has an average power of 1


@numba.njit(parallel=True, fastmath=True, cache=True)
def correlate(y, patterns):
	"""Every pattern at every half symbol. For a y with an average power of 1, other data gives an average power of
	1."""
	out = np.zeros((len(patterns), y.size), np.complex64)
	for shift in range(len(patterns)):
		places = np.flatnonzero(patterns[shift])
		reach = 2 * places[-1]
		scale = 1 / np.sqrt(np.sum(np.abs(patterns[shift]) ** 2))
		for n in numba.prange(max(0, y.size - reach)):
			value = 0j
			for k in places:
				value += y[n + 2 * k] * np.conj(patterns[shift, k])
			out[shift, n] = value * scale
	return out


def likelihood(correlation):
	"""How much more likely each place is a marker than other data, in nats"""
	z = 2 * MARKER_LEVEL * np.abs(correlation).astype(np.float64)
	return (z + np.log(i0e(z)) - MARKER_LEVEL ** 2).astype(np.float32)


@numba.njit(cache=True)
def best_path(score, offsets, step, pace, slide_cost, jump_cost):
	"""The most likely places of the markers. From frame to frame, the place can stay, slide by one half symbol, or jump
	anywhere if samples were lost. score: for [shift, half symbol], in nats. pace: half symbols in a frame. For each
	frame the shift and the place."""
	lanes = len(offsets)
	width = int(np.ceil(pace))
	count = int((score.shape[1] - 4) / pace)
	value = np.zeros((lanes, width), np.float32)
	moves = np.zeros((count, lanes, width), np.int8)
	origin = np.zeros(count, np.int32)
	for k in range(count):
		origin[k] = value.argmax()
		jump = np.float32(value.flat[origin[k]] - np.float32(jump_cost))
		new = np.empty_like(value)
		for lane in range(lanes):
			shift = (lane + step * k) % lanes
			begin = int(k * pace) - int(np.round(offsets[shift]))
			for q in range(width):
				top, move = value[lane, q], 0
				if q > 0 and np.float32(value[lane, q - 1] - np.float32(slide_cost)) > top:
					top, move = np.float32(value[lane, q - 1] - np.float32(slide_cost)), -1
				if q + 1 < width and np.float32(value[lane, q + 1] - np.float32(slide_cost)) > top:
					top, move = np.float32(value[lane, q + 1] - np.float32(slide_cost)), 1
				if jump > top:
					top, move = jump, 2
				at = begin + q
				new[lane, q] = np.float32(top + (score[shift, at] if 0 <= at < score.shape[1] else np.float32(0)))
				moves[k, lane, q] = move
		value = new
	place = value.argmax()
	path = np.empty((count, 2), np.int64)
	for k in range(count - 1, -1, -1):
		lane, q = place // width, place % width
		shift = (lane + step * k) % lanes
		path[k, 0] = shift
		path[k, 1] = int(k * pace) - int(np.round(offsets[shift])) + q
		move = moves[k, lane, q]
		place = origin[k] if move == 2 else place + move
	return path


@numba.njit(cache=True)
def best_levels(rest, lane, break_cost, outlier_costs):
	"""The most likely true places if they stay the same except for a few breaks. rest: the measured ones, in units of
	their noise. lane: stays the same too, also if as many samples as whole frames have are missing. outlier_costs: what
	it costs at most that one is off. For each, the number of the one whose place is taken for its whole stretch."""
	count = rest.size
	cost = np.zeros(count)
	came = np.empty((count, count), np.int32)
	for k in range(count):
		best = np.argmin(cost)
		base = cost[best] + break_cost
		for level in range(count):
			came[k, level] = best if base < cost[level] else level
		for level in range(count):
			is_same = lane[k] == lane[level]
			own = min((rest[k] - rest[level]) ** 2, outlier_costs[k]) if is_same else outlier_costs[k]
			cost[level] = min(cost[level], base) + own
	out = np.empty(count, np.int32)
	level = np.argmin(cost)
	for k in range(count - 1, -1, -1):
		out[k] = level
		level = came[k, level]
	return out


@dataclasses.dataclass
class Run:
	"""Frames between which no sample is missing. first, last: its markers. lane: the shift that frame 0 would have.
	place, pace: of the markers, as a line over the frames' numbers."""
	first: int
	last: int
	lane: int
	place: float
	pace: float
	evidence: float
	lanes: int = 3
	step: int = 2

	def at(self, frame):
		return self.place + frame * self.pace

	def shift(self, frame):
		return (self.lane + self.step * frame) % self.lanes


def refine(power, shift, at):
	"""How far the true places are from those of the path, from the powers of the correlation there and beside it."""
	a, b, c = (power[shift, at + d] for d in (-1, 0, 1))
	return np.clip(0.5 * (a - c) / np.minimum(a - 2 * b + c, -1e-9), -1, 1)


def find_runs(shift, place, evidence, form, break_cost):
	"""The stretches without a loss. place: of the markers themselves."""
	# The clock, first from pairs of markers, then from all stretches together
	lanes = len(form.offsets)
	k = np.arange(len(place))
	pace, noise = form.frame, 0.2
	for lag in (1, 4, 16):
		step = place[lag:] - place[:-lag] - lag * pace
		if not step.size:
			break
		# Most neighbours have no loss between them, so what most of them have in common is the clock
		quiet = np.abs(step - (np.median(step) if lag == 1 else 0)) < 0.7
		if quiet.sum() > 5:
			pace += np.median(step[quiet]) / lag
			if lag == 1:
				spread = np.median(np.abs(step[quiet] - np.median(step[quiet])))
				noise = np.clip(spread / 0.6745 / np.sqrt(2), 0.11, 0.3)
	# The clearer a marker is, the less likely it is at a wrong place
	outlier_costs = np.clip(3 * (evidence.astype(np.float64) - 4), 4, 40)
	for _ in range(2):
		rest = place - k * pace
		level = best_levels(rest / noise, (shift - form.step * k) % lanes, break_cost, outlier_costs)
		edges = np.r_[0, np.flatnonzero(np.diff(level)) + 1, len(place)]
		stretches = []
		for first, last in zip(edges, edges[1:]):
			frames = np.arange(first, last)
			own = (shift[frames] - form.step * frames) % lanes
			lane = int(np.bincount(own, weights=np.maximum(evidence[frames], 0.01), minlength=lanes).argmax())
			on = frames[(own == lane) & (np.abs(rest[frames] - rest[level[first]]) < 5 * noise)]
			if on.size:
				stretches.append((on, lane, np.clip(evidence[on], 0.01, 10)))
		moment = scatter = 0.0
		for on, _, weight in stretches:
			d = on - np.average(on, weights=weight)
			moment += (weight * d * rest[on]).sum()
			scatter += (weight * d * d).sum()
		if scatter > 100:
			pace += moment / scatter
	runs = []
	for on, lane, weight in stretches:
		for first, last in with_signal(on, evidence):
			part = (on >= first) & (on <= last)
			mean = evidence[first:last + 1].mean()
			if mean > (2 if part.sum() > 2 else 4):
				start = np.average(place[on[part]] - on[part] * pace, weights=weight[part])
				runs.append(Run(first, last, lane, start, pace, mean, lanes, form.step))
	return runs


def with_signal(on, evidence, end_cost=14):
	"""The parts of a stretch in which there is a signal: the line of its markers goes on through silence and noise.
	on: its markers. end_cost: how much has to speak against markers in a row until the signal has ended."""
	is_on = np.zeros(on[-1] + 1, bool)
	is_on[on] = True
	parts, k = [], on[0]
	while k <= on[-1]:
		if not is_on[k] or evidence[k] <= 0:
			k += 1
			continue
		first, total, highest = k, 0.0, 0.0
		last = k
		while k <= on[-1] and total > highest - end_cost and total >= 0:
			total += evidence[k] if is_on[k] else 0
			if total > highest and is_on[k]:
				highest, last = total, k
			k += 1
		parts.append((int(first), int(last)))
		k = last + 1
	return parts


def normalize_power(y, reach, block=16):
	"""y with an average power of 1 around each sample: over reach blocks on both sides of the start of each block, and
	with a gain that is a line in between"""
	blocks = -(-y.size // block)
	powers = np.sum(np.abs(np.pad(y, (0, blocks * block - y.size)).reshape(blocks, block)) ** 2, axis=1, dtype=np.float64)
	padded = np.pad(powers, reach)
	around = np.array([padded[k:k + 2 * reach].sum() for k in range(blocks + 1)]) / (2 * reach * block)
	gains = 1 / np.sqrt(np.maximum(around, 1e-12))
	return (y * np.interp(np.arange(y.size) / block, np.arange(blocks + 1), gains)).astype(np.complex64)


def without_carrier(x, carrier):
	"""x after the matched filter, with an average power of 1. carrier: as a share of the sample rate."""
	turn = np.exp(-2j * np.pi * carrier * np.arange(x.size)).astype(np.complex64)
	return normalize_power(np.convolve(x * turn, MATCHED, mode="same"), int(FRAME / 8) // 16)


@dataclasses.dataclass
class Markers:
	"""The best place for each frame's marker, and what follows from them. score: for [shift, half symbol]. shift, at:
	where the pattern begins. places: where the frame begins."""
	score: np.ndarray
	shift: np.ndarray
	at: np.ndarray
	places: np.ndarray
	evidence: np.ndarray
	runs: list


def find_markers(y, form, options):
	match = correlate(y, form.patterns)
	score = likelihood(match)
	shift, at = best_path(score, form.offsets, form.step, form.frame, options.slide_cost, options.jump_cost).T
	at = np.clip(at, 1, y.size - 2)
	places = at + refine(np.abs(match) ** 2, shift, at) + form.offsets[shift]
	evidence = score[shift, at]
	return Markers(score, shift, at, places, evidence, find_runs(shift, places, evidence, form, options.break_cost))


# Symbols

def equalize(half, taps):
	"""One output for each symbol."""
	reach = taps.size // 2
	return np.convolve(half, taps[::-1])[reach:reach + half.size][::2].astype(np.complex64)


def measure_phase(y, block, reach, sides=(1, 1), power=4):
	"""The phase of each symbol, up to a multiple of 1 / power turns. sides: whether blocks before and after one count
	for its phase."""
	blocks = y.size // block
	powers = (y[:blocks * block].reshape(blocks, -1) ** power).sum(1).astype(np.complex128)
	sums = np.r_[0, np.cumsum(-powers if power == 4 else powers)]
	k = np.arange(blocks)
	around = sums[np.minimum(k + reach * sides[1] + 1, blocks)] - sums[np.maximum(k - reach * sides[0], 0)]
	return np.interp(np.arange(y.size), (k + 0.5) * block, np.unwrap(np.angle(around)) / power)


def decide(y, turn):
	"""The symbols of QPSK that are nearest to y, turned like y."""
	steady = y * np.exp(-1j * turn)
	return (np.sign(steady.real) + 1j * np.sign(steady.imag)) * np.exp(1j * turn)


def learning_blocks(gathered, options):
	"""The parts of some signals that the equalizer learns from: those for the first rounds, and those for the last"""
	size = 2 * options.equalizer_block
	blocks = [half[i:i + size] for half in gathered for i in range(0, half.size - size + 1, size)]
	symbols = sum(half.size for half in gathered) // 2
	step = next(step for step in (4, 2, 1) if symbols >= step * options.equalizer_least or step == 1)
	return blocks[::step], blocks[::max(1, step // 2)]


def learn_taps(blocks, taps, options):
	"""The filter that brings the symbols of some signals closest to what is decided for them with another filter"""
	reach = 2 * options.equalizer
	covariance, target = np.zeros((2 * reach + 1,) * 2, np.complex128), np.zeros(2 * reach + 1, np.complex128)
	for half in blocks:
		y = equalize(half, taps)
		wanted = decide(y, measure_phase(y, options.phase_block, options.phase_reach))
		windows = np.lib.stride_tricks.sliding_window_view(half, 2 * reach + 1)[::2]
		windows = windows[:len(windows) // 4 * 4].astype(np.complex128)
		covariance += windows.conj().T @ windows
		target += windows.conj().T @ wanted[reach // 2:][:len(windows)]
	covariance += 1e-3 * np.trace(covariance).real / len(covariance) * np.eye(len(covariance))
	return np.linalg.solve(covariance, target).astype(np.complex64)


@dataclasses.dataclass
class Frame:
	where: float  # samples from the start of the signal
	kind: str
	data: np.ndarray | None  # corrected and not randomized
	corrected: np.ndarray  # symbols in each codeword, -1 where it failed
	es_n0: float = np.nan
	errors: float = np.nan  # share of the channel's bits


class Window:
	def __init__(self, x, rate, options):
		self.options, self.rate = options, rate
		count = int(x.size * HALF_RATE / rate)
		self.x = interpolate(x, resampling_bank(rate), np.arange(count) * (rate / HALF_RATE))
		self.taps = np.ones(1, np.complex64)
		self.runs = []
		for carrier in find_carriers(self.x, 4, options.carrier_range / HALF_RATE, options.carrier_fft):
			self.look_for_markers(carrier * HALF_RATE)
			if self.runs:
				break
		if self.runs and options.equalizer:
			self.learn_equalizer()

	def look_for_markers(self, carrier):
		self.carrier = carrier
		self.y = without_carrier(self.x, carrier / HALF_RATE)
		markers = find_markers(self.y, AHRPT, self.options)
		self.score, self.places, self.runs = markers.score, markers.places, markers.runs

	# Symbols

	def halves(self, run, first, last):
		"""Two samples for each symbol of the frames from marker first to marker last, that one included, on the timing
		of a run. They begin with the period of the puncturing in which frame first begins."""
		shift = run.shift(first)
		count = int(np.ceil(((last - first) * FRAME_BITS + shift + 38) / 3)) * 4
		places = run.at(first) + (np.arange(count) - shift * BIT) * run.pace / FRAME
		return interpolate(self.y, BETWEEN, places)

	def steady(self, half, sides=(1, 1)):
		"""The equalized symbols without the turning of their phase, but still turned by a multiple of 90 degrees."""
		y = equalize(half, self.taps)
		turn = measure_phase(y, self.options.phase_block, self.options.phase_reach, sides)
		return (y * np.exp(-1j * turn)).astype(np.complex64)

	def learn_equalizer(self):
		gathered = [self.halves(run, run.first, run.last) for run in self.runs if run.last > run.first]
		if sum(half.size for half in gathered) >= 8 * FRAME:
			rough, last = learning_blocks(gathered, self.options)
			for _ in range(self.options.equalizer_rounds):
				self.taps = learn_taps(rough, self.taps, self.options)
			self.rough_taps, self.taps = self.taps, learn_taps(last, self.taps, self.options)

	def snr(self):
		"""Es/N0 in dB, from the markers. Unlike that of the frames, it is right however weak the signal is."""
		signal = noise = 0.0
		for run in self.runs:
			if run.last == run.first:
				continue
			y = equalize(self.halves(run, run.first, run.last), self.taps)
			for k in range(run.first, run.last + 1):
				pattern = PATTERNS[run.shift(k)]
				known = np.flatnonzero((pattern.real != 0) & (pattern.imag != 0))
				begin = ((k - run.first) * FRAME_BITS + run.shift(run.first)) // 3 * 2
				got, sent = y[begin + known], pattern[known]
				gain = np.vdot(sent, got) / (2 * known.size)
				rest = (np.abs(got - gain * sent) ** 2).sum() / (known.size - 1)
				signal += 2 * abs(gain) ** 2 - rest / known.size
				noise += rest
		return 10 * np.log10(max(signal, 1e-9) / noise) if noise else np.nan

	# Frames

	def decode_run(self, run):
		if run.last == run.first:
			return
		y = self.steady(self.halves(run, run.first, run.last))
		begins = [((k - run.first) * FRAME_BITS + run.shift(run.first)) // 3 * 2
			for k in range(run.first, run.last + 1)]
		markers = [np.vdot(PATTERNS[run.shift(run.first + i)], y[b:b + 24]) for i, b in enumerate(begins)]
		for i, k in enumerate(range(run.first, run.last)):
			# Both markers have a say, in case one is weak
			turn = np.round(np.angle(markers[i] + markers[i + 1]) * 2 / np.pi)
			soft = soft_bits((y[begins[i]:] * 1j ** -turn).astype(np.complex64), run.shift(k), FRAME_BITS + 32)
			yield k, as_frame(bitstream.solve_frame(soft, np.zeros(1024, bool), rounds=self.options.rounds))

	def decode_break(self, left, right, margin):
		"""The frames around the break between two runs, from the last marker of one to the first of the other. margin:
		how many frames further out to begin and to end, if the runs have them."""
		a, b = max(left.first, left.last - margin), min(right.last, right.first + margin)
		between = (right.at(b) - left.at(a)) / left.pace  # frames that are there
		if not 0.05 < between < 2.2 + 2 * margin:
			return
		frames = count_frames(left, a, right, b)
		hole = max(0, int(round((frames - between) * FRAME_BITS)))  # bits
		present = frames * FRAME_BITS - hole
		span = int(np.ceil(present / FRAME_BITS))

		# The bits that are there, once on the timing and phase of the left side, and once on those of the right
		lead = min(1, a - left.first)
		y = self.steady(self.halves(left, a - lead, a + span), sides=(1, 0))
		begin = (lead * FRAME_BITS + left.shift(a - lead)) // 3 * 2
		turn = np.round(np.angle(np.vdot(PATTERNS[left.shift(a)], y[begin:begin + 24])) * 2 / np.pi)
		before = soft_bits((y[begin:] * 1j ** -turn).astype(np.complex64), left.shift(a), present + 32)
		lead = min(1, right.last - b)
		y = self.steady(self.halves(right, b - span, b + lead), sides=(0, 1))
		begin = (span * FRAME_BITS + right.shift(b - span)) // 3 * 2
		turn = np.round(np.angle(np.vdot(PATTERNS[right.shift(b)], y[begin:begin + 24])) * 2 / np.pi)
		after = soft_bits((y * 1j ** -turn).astype(np.complex64), right.shift(b - span), span * FRAME_BITS + 32)
		after = after[:, span * FRAME_BITS - present:]
		solved = bitstream.solve_broken(before, after, frames, rounds=self.options.rounds, cuts=self.options.cuts)
		for n, (frame, change) in enumerate(solved):
			yield a + n / frames * (b - a), as_frame(frame, f"broken, {hole} bits missing after {change}")

	def decode_apart(self, run, frame):
		"""A frame once more, with the timing of each side taken from its own marker alone. A single lost sample, or one
		near it, can be too little to be seen as a break."""
		sides = []
		for marker in (frame, frame + 1):
			place = self.places[marker] - marker * run.pace
			if abs(place - run.place) > 1.5:
				return []
			sides.append(Run(marker, marker, run.lane, place, run.pace, run.evidence))
		return [found for _, found in self.decode_break(*sides, 0)]

	def marker_between(self, left, right):
		"""The best marker between two runs as a run of its own. It wasn't clear enough to be believed without a frame
		that proves it."""
		first, last = int(left.at(left.last) + FRAME / 20), int(right.at(right.first) - FRAME / 20)
		if last - first < 2:
			return None
		shift, at = np.unravel_index(np.argmax(self.score[:, first:last]), (3, last - first))
		at += first
		if self.score[shift, at] < 4:
			return None
		k = left.last + 1
		power = self.score[shift, at - 1:at + 2]
		curve = min(power[0] - 2 * power[1] + power[2], -1e-9)
		place = at + np.clip(0.5 * (power[0] - power[2]) / curve, -1, 1) + shift * BIT
		return Run(k, k, (shift - 2 * k) % 3, place - k * left.pace, left.pace, self.score[shift, at])


def count_frames(left, a, right, b):
	"""How many were sent between two markers, if no more were lost than has to be. The puncturing tells it modulo 3."""
	frames = max(1, int(np.ceil((right.at(b) - left.at(a)) / left.pace - 0.02)))
	while (left.shift(a) + 2 * frames - right.shift(b)) % 3:
		frames += 1
	return frames


def soft_bits(y, shift, count):
	"""C1 and C2 of count bits, 0 where they weren't sent. y begins with a period of the puncturing, and the first bit
	is number shift of it."""
	return bitstream.depuncture(y.view(np.float32), shift, count, bitstream.AHRPT)


def as_frame(solved, kind="whole"):
	data = solved.data if solved.data is not None and solved.data[4] >> 6 == VERSION else None
	return Frame(0, kind, data, solved.corrected, solved.es_n0,
		solved.wrong / solved.received if solved.received else np.nan)


class Found:
	"""The frames of a window by their place, counted in frames. A good one takes the place of a failed attempt."""

	def __init__(self):
		self.frames = {}

	def add(self, where, frame):
		good = [(at, other) for at, other in self.frames.items() if other.data is not None]
		if frame.data is None:
			if not any(abs(at - where) < 0.4 for at in self.frames):
				self.frames[where] = frame
		elif not any(np.array_equal(other.data, frame.data) for _, other in good):
			for at in [at for at, other in self.frames.items() if abs(at - where) < 0.4 and other.data is None]:
				del self.frames[at]
			self.frames[where] = frame

	def has(self, where):
		return any(abs(at - where) < 0.1 and frame.data is not None for at, frame in self.frames.items())


def receive_window(x, rate, options=Options()):
	"""All frames of a window, with their places in half symbols."""
	window = Window(x, rate, options)
	found = Found()
	for run in window.runs:
		for k, frame in window.decode_run(run):
			found.add(k, frame)
			if frame.data is None:
				for second in window.decode_apart(run, k):
					found.add(k, second)
	for left, right in zip(window.runs, window.runs[1:]):
		frames = list(window.decode_break(left, right, 0))
		is_complete = all(frame.data is not None for _, frame in frames)
		if not is_complete:
			middle = window.marker_between(left, right)
			parts = [(left, middle), (middle, right)] if middle else []
			# With a false one, more frames seem to be lost than without it
			sent = count_frames(left, left.last, right, right.first)
			if sum(count_frames(a, a.last, b, b.first) for a, b in parts) != sent:
				parts = []
			for a, b in parts:
				frames += window.decode_break(a, b, 0)
		# If a frame beside the break failed too, its marker may have been counted to the wrong side
		if not (is_complete and all(run.last == run.first or found.has(k)
				for run, k in ((left, left.last - 1), (right, right.first)))):
			frames += window.decode_break(left, right, 1)
		for k, frame in frames:
			found.add(k, frame)
	frames = [found.frames[k] for k in sorted(found.frames)]
	for k, frame in zip(sorted(found.frames), frames):
		frame.where = float(np.interp(k, np.arange(len(window.places)), window.places))
	return frames, window


def receive(x, rate, options=Options()):
	"""All frames of a signal, in windows that overlap."""
	per_half = rate / HALF_RATE
	size = int(options.window * FRAME * per_half)
	margin = options.margin * FRAME * per_half
	result = []
	for start in range(0, max(1, x.size - int(2 * margin)), size - int(2 * margin)):
		frames, _ = receive_window(x[start:start + size], rate, options)
		low = 0 if start == 0 else margin
		high = np.inf if start + size >= x.size else size - margin
		for frame in frames:
			at = frame.where * per_half
			frame.where = start + at
			recent = [other.data for other in result[-6:] if other.data is not None]
			if low <= at < high and not (frame.data is not None and any(np.array_equal(frame.data, d) for d in recent)):
				result.append(frame)
	return result


def read_cs8(path, start, count, sample_rate):
	raw = np.fromfile(path, np.int8, 2 * count, offset=2 * round(start * sample_rate)).astype(np.float32)
	return (raw[::2] + 1j * raw[1::2]).astype(np.complex64)


def main():
	parser = argparse.ArgumentParser(description="Decodes a recording of Metop's AHRPT to CADUs")
	parser.add_argument("recording", help="8-bit I and Q, as the HackRF delivers them")
	parser.add_argument("--rate", type=float, default=6e6, help="samples per second")
	parser.add_argument("--start", type=float, default=0, help="seconds")
	parser.add_argument("--seconds", type=float, default=1)
	parser.add_argument("--output", help="writes the good frames, derandomized and corrected")
	arguments = parser.parse_args()
	x = read_cs8(arguments.recording, arguments.start, int(arguments.seconds * arguments.rate), arguments.rate)
	frames = receive(x, arguments.rate)
	good = [frame for frame in frames if frame.data is not None]
	es_n0, errors = np.array([(frame.es_n0, frame.errors) for frame in frames]).reshape(-1, 2).T
	print(f"{len(good)} of {len(frames)} frames good, {sum(frame.kind != 'whole' for frame in frames)} with a break, "
		f"Es/N0 {np.nanmedian(es_n0):.1f} dB, BER {np.nanmean(errors):.1e}")
	if arguments.output:
		np.array([frame.data for frame in good]).tofile(arguments.output)


if __name__ == "__main__":
	main()
