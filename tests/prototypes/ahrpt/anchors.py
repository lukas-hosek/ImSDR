# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""A receiver for Metop's AHRPT without loops and without a lock.

The sync marker of each frame, coded, always gives the same 17 symbols. They are found before anything is decoded, and
tell everything about the frame between two of them: its position, its phase, the place in the puncturing, and how many
samples are missing. The signal is worked off in windows of some 30 frames, and each begins from nothing. So there is no
state that a fade or a lost sample could spoil.

	.venv/bin/python tests/prototypes/ahrpt/anchors.py RECORDING.cs8 [--start 60] [--seconds 10] [--output FILE.cadu]

Places count half symbols at the nominal symbol rate, from the start of the window. Two samples for each symbol are all
that is left of the signal after the first step.
"""
import argparse
import dataclasses
import sys
from pathlib import Path

import numba
import numpy as np
from scipy.special import i0e

import decode

sys.path.insert(0, str(Path(__file__).parents[3]))
from tests.reference import bitstream

FRAME_BITS = bitstream.CADU_BITS
FRAME = FRAME_BITS * 4 / 3  # half symbols
BIT = 4 / 3  # half symbols
HALF_RATE = 2 * decode.SYMBOL_RATE
VERSION = 1  # the first two bits after the marker, in every frame of this format
MARKER_SIGNS = [(1 - 2.0 * c.astype(int)).astype(np.float32)
	for c in bitstream.encode(np.r_[bitstream.ASM, bitstream.ASM[:6]])]


@dataclasses.dataclass
class Options:
	window: int = 32  # frames
	margin: int = 4  # frames at both ends of a window that only help with those between them
	carrier_range: float = 250e3  # Hz on each side
	carrier_fft: int = 32768
	jump_cost: float = 14  # nats: samples are lost once in some dozen frames, and the marker is at any of 32768 places
	slide_cost: float = 3  # nats
	break_cost: float = 10  # in units of the variance of a marker's place
	phase_block: int = 64  # symbols
	phase_reach: int = 4  # blocks on each side that count for the phase of one
	equalizer: int = 6  # symbols on each side, 0 for none
	equalizer_rounds: int = 5
	equalizer_skip: int = 4  # it learns from every so many symbols
	cuts: int = 32  # bytes between the places where a break is tried, if it can't be seen
	rounds: int = 6  # of decoding again with the codewords that are solved already
	tolerance: float = 0.03  # how much worse than the best path a frame may be
	marker_agreement: float = 0.75  # from -1 to 1. True markers have 0.97 at 4 dB, noise that looks like one up to 0.7


# Filters

def _windowed_sinc(t, passband, stopband, reach):
	"""A low-pass filter at the times t in samples. passband, stopband: as shares of the sample rate."""
	cutoff = passband + stopband
	return cutoff * np.sinc(cutoff * t) * np.i0(7.9 * np.sqrt(np.maximum(0, 1 - (t / reach) ** 2))) / np.i0(7.9)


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


MATCHED = (decode.root_raised_cosine(np.arange(-16, 17) / 2, decode.ROLL_OFF) / 2).astype(np.float32)
BETWEEN = filter_bank(0.41, 0.59, 8)


# The markers

def _marker_patterns():
	"""The symbols of the coded marker that don't depend on the bits before it, for the three places in the puncturing
	where it can begin. Index 0 is the first symbol of the puncturing's period."""
	patterns = np.zeros((3, 24), np.complex64)
	for shift in range(3):
		for t in range(6, 32):
			first, place = 2 * ((shift + t) // 3), (shift + t) % 3
			if place == 0:
				patterns[shift, first] = MARKER_SIGNS[0][t] + 1j * MARKER_SIGNS[1][t]
			elif place == 1:
				patterns[shift, first + 1] += 1j * MARKER_SIGNS[1][t]
			else:
				patterns[shift, first + 1] += MARKER_SIGNS[0][t]
	return patterns


PATTERNS = _marker_patterns()


@numba.njit(parallel=True, fastmath=True, cache=True)
def correlate(y, patterns):
	"""Every pattern at every half symbol. For a y with an average power of 1, other data gives an average power of
	1."""
	out = np.zeros((3, y.size), np.complex64)
	for shift in range(3):
		places = np.flatnonzero(patterns[shift])
		scale = 1 / np.sqrt(np.sum(np.abs(patterns[shift]) ** 2))
		for n in numba.prange(y.size - 48):
			value = 0j
			for k in places:
				value += y[n + 2 * k] * np.conj(patterns[shift, k])
			out[shift, n] = value * scale
	return out


@numba.njit(fastmath=True, cache=True)
def best_path(score, pace, slide_cost, jump_cost):
	"""The most likely places of the markers. From frame to frame, the place can stay, slide by one half symbol, or jump
	anywhere if samples were lost. score: for [shift, half symbol], in nats. pace: half symbols in a frame. For each
	frame the shift and the place."""
	width = int(np.ceil(pace))
	count = int((score.shape[1] - 4) / pace)
	value = np.zeros((3, width), np.float32)
	moves = np.zeros((count, 3, width), np.int8)
	origin = np.zeros(count, np.int32)
	for k in range(count):
		origin[k] = value.argmax()
		jump = value.flat[origin[k]] - jump_cost
		new = np.empty_like(value)
		for lane in range(3):
			shift = (lane + 2 * k) % 3
			begin = int(k * pace) - int(np.round(shift * BIT))
			for q in range(width):
				top, move = value[lane, q], 0
				if q > 0 and value[lane, q - 1] - slide_cost > top:
					top, move = value[lane, q - 1] - slide_cost, -1
				if q + 1 < width and value[lane, q + 1] - slide_cost > top:
					top, move = value[lane, q + 1] - slide_cost, 1
				if jump > top:
					top, move = jump, 2
				at = begin + q
				new[lane, q] = top + (score[shift, at] if 0 <= at < score.shape[1] else 0)
				moves[k, lane, q] = move
		value = new
	place = value.argmax()
	path = np.empty((count, 2), np.int64)
	for k in range(count - 1, -1, -1):
		lane, q = place // width, place % width
		shift = (lane + 2 * k) % 3
		path[k, 0] = shift
		path[k, 1] = int(k * pace) - int(np.round(shift * BIT)) + q
		move = moves[k, lane, q]
		place = origin[k] if move == 2 else place + move
	return path


@numba.njit(cache=True)
def best_levels(rest, break_cost, outlier_costs):
	"""The most likely true places if they stay the same except for a few breaks. rest: the measured ones, in units of
	their noise. outlier_costs: what it costs at most that one is off. For each, the number of the one whose place is
	taken for its whole stretch."""
	count = rest.size
	cost = np.zeros(count)
	came = np.empty((count, count), np.int32)
	for k in range(count):
		best = np.argmin(cost)
		base = cost[best] + break_cost
		for level in range(count):
			came[k, level] = best if base < cost[level] else level
		for level in range(count):
			cost[level] = min(cost[level], base) + min((rest[k] - rest[level]) ** 2, outlier_costs[k])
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

	def at(self, frame):
		return self.place + frame * self.pace

	def shift(self, frame):
		return (self.lane + 2 * frame) % 3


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
		for carrier in self.carriers():
			self.look_for_markers(carrier)
			if self.runs:
				break
		if self.runs and options.equalizer:
			self.learn_equalizer()

	def carriers(self):
		"""Where the carrier may be, the best guess first. The fourth power has a line at four times its frequency, but
		so does a spur. The sum of short spectra also finds a signal that is there for only a part of the window."""
		size = self.options.carrier_fft
		shape = np.hanning(size).astype(np.float32)
		spectrum = np.zeros(size, np.float32)
		for start in range(0, self.x.size - size + 1, size // 2):
			spectrum += np.abs(np.fft.fft(self.x[start:start + size] ** 4 * shape)) ** 2
		frequency = np.fft.fftfreq(size, 1 / HALF_RATE)
		spectrum[np.abs(frequency) > 4 * self.options.carrier_range] = 0
		for _ in range(3):
			peak = int(np.argmax(spectrum))
			yield frequency[peak] / 4
			spectrum[np.abs(frequency - frequency[peak]) < 3 * HALF_RATE / size] = 0

	def look_for_markers(self, carrier):
		self.carrier = carrier
		turn = np.exp(-2j * np.pi * carrier / HALF_RATE * np.arange(self.x.size)).astype(np.complex64)
		y = np.convolve(self.x * turn, MATCHED, mode="same")
		length = int(FRAME) // 4
		power = np.convolve(np.abs(y) ** 2, np.ones(length, np.float32) / length, mode="same")
		self.y = y = (y / np.sqrt(np.maximum(power, 1e-12))).astype(np.complex64)
		match = correlate(y, PATTERNS)
		# How much more likely each place is a marker than other data. A marker's correlation is about 3.5
		z = 7 * np.abs(match)
		score = (z + np.log(i0e(z)) - 3.5 ** 2).astype(np.float32)
		path = best_path(score, FRAME, self.options.slide_cost, self.options.jump_cost)
		self.find_runs(path, np.abs(match) ** 2, score)

	def find_runs(self, path, power, score):
		shift, at = path.T
		at = np.clip(at, 1, power.shape[1] - 2)
		a, b, c = (power[shift, at + d] for d in (-1, 0, 1))
		curve = np.minimum(a - 2 * b + c, -1e-9)
		self.score = score
		self.places = place = at + np.clip(0.5 * (a - c) / curve, -1, 1) + shift * BIT
		self.evidence = evidence = score[shift, at]

		# The clock, first from pairs of markers, then from all stretches together
		k = np.arange(len(place))
		pace, noise = FRAME, 0.2
		for lag in (1, 4, 16):
			step = place[lag:] - place[:-lag] - lag * pace
			# Most neighbours have no loss between them, so what most of them have in common is the clock
			quiet = np.abs(step - (np.median(step) if lag == 1 else 0)) < 0.7
			if quiet.sum() > 5:
				pace += np.median(step[quiet]) / lag
				if lag == 1:
					spread = np.median(np.abs(step[quiet] - np.median(step[quiet])))
					noise = np.clip(spread / 0.6745 / np.sqrt(2), 0.11, 0.3)
		# The clearer a marker is, the less likely it is at a wrong place
		outlier_costs = np.clip(3 * (evidence - 4), 4, 40)
		for _ in range(2):
			rest = place - k * pace
			level = best_levels(rest / noise, self.options.break_cost, outlier_costs)
			edges = np.r_[0, np.flatnonzero(np.diff(level)) + 1, len(place)]
			stretches = []
			for first, last in zip(edges, edges[1:]):
				frames = np.arange(first, last)
				lanes = (shift[frames] - 2 * frames) % 3
				lane = int(np.bincount(lanes, weights=np.maximum(evidence[frames], 0.01), minlength=3).argmax())
				on = frames[(lanes == lane) & (np.abs(rest[frames] - rest[level[first]]) < 5 * noise)]
				if on.size:
					stretches.append((on, lane, np.clip(evidence[on], 0.01, 10)))
			moment = scatter = 0.0
			for on, _, weight in stretches:
				d = on - np.average(on, weights=weight)
				moment += (weight * d * rest[on]).sum()
				scatter += (weight * d * d).sum()
			if scatter > 100:
				pace += moment / scatter
		self.runs = []
		for on, lane, weight in stretches:
			mean = evidence[on[0]:on[-1] + 1].mean()
			if mean > (2 if on.size > 2 else 4):
				start = np.average(place[on] - on * pace, weights=weight)
				self.runs.append(Run(int(on[0]), int(on[-1]), lane, start, pace, mean))

	# Symbols

	def halves(self, run, first, last):
		"""Two samples for each symbol of the frames from marker first to marker last, that one included, on the timing
		of a run. They begin with the period of the puncturing in which frame first begins."""
		shift = run.shift(first)
		count = int(np.ceil(((last - first) * FRAME_BITS + shift + 38) / 3)) * 4
		places = run.at(first) + (np.arange(count) - shift * BIT) * run.pace / FRAME
		return interpolate(self.y, BETWEEN, places)

	def steady(self, half, sides=(1, 1), taps=None):
		"""The equalized symbols without the turning of their phase, but still turned by a multiple of 90 degrees.
		sides: whether blocks before and after one count for its phase. Also the angle that was taken away."""
		y = equalize(half, self.taps if taps is None else taps)
		block, reach = self.options.phase_block, self.options.phase_reach
		blocks = y.size // block
		sums = np.r_[0, np.cumsum(-(y[:blocks * block].reshape(blocks, -1) ** 4).sum(1))]
		k = np.arange(blocks)
		fourth = sums[np.minimum(k + reach * sides[1] + 1, blocks)] - sums[np.maximum(k - reach * sides[0], 0)]
		turn = np.interp(np.arange(y.size), (k + 0.5) * block, np.unwrap(np.angle(fourth)) / 4)
		return (y * np.exp(-1j * turn)).astype(np.complex64), turn

	def learn_equalizer(self):
		"""The filter that brings the symbols closest to their own decisions."""
		reach = 2 * self.options.equalizer
		gathered = [self.halves(run, run.first, run.last) for run in self.runs if run.last > run.first]
		if sum(half.size for half in gathered) < 8 * FRAME:
			return
		for _ in range(self.options.equalizer_rounds):
			covariance, target = np.zeros((2 * reach + 1,) * 2, np.complex128), np.zeros(2 * reach + 1, np.complex128)
			for half in gathered:
				y, turn = self.steady(half)
				wanted = (np.sign(y.real) + 1j * np.sign(y.imag)) * np.exp(1j * turn)
				windows = np.lib.stride_tricks.sliding_window_view(half, 2 * reach + 1)[::2]
				part = slice(None, None, self.options.equalizer_skip)
				windows, wanted = windows[part], wanted[reach // 2:][:len(windows)][part]
				covariance += windows.conj().T @ windows
				target += windows.conj().T @ wanted
			covariance += 1e-3 * np.trace(covariance).real / len(covariance) * np.eye(len(covariance))
			self.taps = np.linalg.solve(covariance, target).astype(np.complex64)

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
		y, _ = self.steady(self.halves(run, run.first, run.last))
		begins = [((k - run.first) * FRAME_BITS + run.shift(run.first)) // 3 * 2
			for k in range(run.first, run.last + 1)]
		markers = [np.vdot(PATTERNS[run.shift(run.first + i)], y[b:b + 24]) for i, b in enumerate(begins)]
		for i, k in enumerate(range(run.first, run.last)):
			# Both markers have a say, in case one is weak
			turn = np.round(np.angle(markers[i] + markers[i + 1]) * 2 / np.pi)
			soft = soft_bits((y[begins[i]:] * 1j ** -turn).astype(np.complex64), run.shift(k), FRAME_BITS + 32)
			yield k, solve_frame(soft, np.zeros(1024, bool), self.options)

	def decode_break(self, left, right, margin):
		"""The frames around the break between two runs, from the last marker of one to the first of the other. margin:
		how many frames further out to begin and to end, if the runs have them."""
		a, b = max(left.first, left.last - margin), min(right.last, right.first + margin)
		between = (right.at(b) - left.at(a)) / left.pace  # frames that are there
		if not 0.05 < between < 2.2 + 2 * margin:
			return
		# How many were sent: the puncturing tells it modulo 3
		frames = max(1, int(np.ceil(between - 0.02)))
		while (left.shift(a) + 2 * frames - right.shift(b)) % 3:
			frames += 1
		hole = max(0, int(round((frames - between) * FRAME_BITS)))  # bits
		present = frames * FRAME_BITS - hole
		span = int(np.ceil(present / FRAME_BITS))

		# The bits that are there, once on the timing and phase of the left side, and once on those of the right
		lead = min(1, a - left.first)
		y, _ = self.steady(self.halves(left, a - lead, a + span), sides=(1, 0))
		begin = (lead * FRAME_BITS + left.shift(a - lead)) // 3 * 2
		turn = np.round(np.angle(np.vdot(PATTERNS[left.shift(a)], y[begin:begin + 24])) * 2 / np.pi)
		before = soft_bits((y[begin:] * 1j ** -turn).astype(np.complex64), left.shift(a), present + 32)
		lead = min(1, right.last - b)
		y, _ = self.steady(self.halves(right, b - span, b + lead), sides=(0, 1))
		begin = (span * FRAME_BITS + right.shift(b - span)) // 3 * 2
		turn = np.round(np.angle(np.vdot(PATTERNS[right.shift(b)], y[begin:begin + 24])) * 2 / np.pi)
		after = soft_bits((y * 1j ** -turn).astype(np.complex64), right.shift(b - span), span * FRAME_BITS + 32)
		after = after[:, span * FRAME_BITS - present:]
		for n, frame in enumerate(join(before, after, frames, hole, self.options)):
			yield a + n / frames * (b - a), frame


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


def equalize(half, taps):
	"""One output for each symbol."""
	reach = taps.size // 2
	return np.convolve(half, taps[::-1])[reach:reach + half.size][::2].astype(np.complex64)


@numba.njit(cache=True)
def soft_bits(y, shift, count):
	"""C1 and C2 of count bits, 0 where they weren't sent. y begins with a period of the puncturing, and the first bit
	is number shift of it."""
	out = np.zeros((2, count), np.float32)
	for t in range(count):
		first, place = 2 * ((shift + t) // 3), (shift + t) % 3
		if place == 0:
			out[0, t], out[1, t] = y[first].real, y[first].imag
		elif place == 1:
			out[1, t] = y[first + 1].imag
		else:
			out[0, t] = y[first + 1].real
	return out


def coded_signs(bits):
	return np.array(bitstream.encode(bits)) * np.float32(-2) + np.float32(1)


def frame_signs(data):
	"""The channel's bits for a frame and for the first 6 bits of the next."""
	return coded_signs(np.r_[np.unpackbits(bitstream.randomize(data[None])[0]), bitstream.ASM[:6]])


def solve_frame(soft, unknown, options, kind="whole"):
	"""soft: the bits of a frame and of the marker after it, 0 where nothing was received. unknown: flags for the bytes
	that are missing."""
	bits = np.empty(FRAME_BITS + 6, np.uint8)
	bits[:32] = bitstream.ASM
	corrected, solved = np.zeros(4, int), np.zeros(4, bool)
	data = np.empty(1024, np.uint8)
	known, best = np.full(FRAME_BITS + 6 - 32, -1, np.int8), None
	result = Frame(0, kind, None, corrected)
	if not has_markers(soft, options.marker_agreement):
		corrected[:] = -1
		return result
	soft = soft[:, :FRAME_BITS + 6]
	for _ in range(options.rounds):
		metric = bitstream.viterbi(soft[0, 32:], soft[1, 32:], bitstream.ASM_END, bitstream.ASM_BEGIN, bits[32:],
			known)
		if best is None:
			best = metric
			result.es_n0, result.errors = quality(soft, coded_signs(bits))
		received = np.packbits(bits[:FRAME_BITS])
		received[4:] ^= bitstream.RANDOMIZER
		received[:4] = bitstream.MARKER
		now = np.zeros(4, int)
		bitstream.rs_correct_frame(received, unknown, now)
		news = (now >= 0) & ~solved
		corrected[~solved] = now[~solved]
		if not news.any():
			return result
		solved |= news
		for lane in np.flatnonzero(news):
			data[4 + lane::4] = received[4 + lane::4]
		if solved.all():
			break
		# The codewords that are solved are certain, and help with the bits between them
		certain = np.zeros(1024, bool)
		for lane in np.flatnonzero(solved):
			certain[4 + lane::4] = True
		sent = np.unpackbits(data[4:] ^ bitstream.RANDOMIZER).astype(np.int8)
		known[:-6] = np.where(np.repeat(certain[4:], 8), sent, -1)
	if solved.all() and data[4] >> 6 == VERSION and not is_periodic(data):
		data[:4] = bitstream.MARKER
		# Coded again, it has to be about as close to what was received as the best path was
		signs = frame_signs(data)
		if best - (soft * signs)[:, 32:].sum() < options.tolerance * np.abs(soft[:, 32:]).sum():
			result.data = data
			result.es_n0, result.errors = quality(soft, signs)
	return result


def is_periodic(data):
	"""Whether the bits that were sent repeat after 96. Most such patterns are codewords without any errors, for example
	when all of a codeword's symbols are the same. No signal at all gives bits that repeat after 1, and a strong
	carrier, because of the puncturing, after 3. A satellite never sends them."""
	sent = data[4:] ^ bitstream.RANDOMIZER
	return np.mean(sent[12:] == sent[:-12]) > 0.5


def quality(soft, signs):
	"""Es/N0 in dB, and the share of wrong channel bits."""
	agreement = (soft * signs)[soft != 0]
	if agreement.size < FRAME_BITS / 8:
		return np.nan, np.nan
	return 10 * np.log10(agreement.mean() ** 2 / agreement.var()), np.mean(agreement < 0)


def has_markers(soft, least):
	"""Whether the markers at both ends of a frame are there and the right way up. One that is mostly missing doesn't
	count, but then the other has to be complete."""
	signs = np.array(MARKER_SIGNS)[:, 6:32]  # the first 6 bits depend on those before the marker
	received = []
	for at in (0, FRAME_BITS):
		marker = soft[:, at + 6:at + 32]
		count = np.count_nonzero(marker)
		if count > 17:
			received.append(count)
			if (marker * signs).sum() < least * np.abs(marker).sum():
				return False
	return max(received, default=0) >= 34


def join(before, after, frames, hole, options):
	"""The frames of a break, from the same bits on the timing of each side: the change is where the one stops to fit to
	the best path through it, and the other begins to. hole: the bits that are missing there."""
	present = before.shape[1] - 32
	index = np.arange(present + 6)
	ends = before[:, :present + 6], after[:, :present + 6]
	decoded = np.zeros((2, present + 6), np.uint8)
	decoded[0, :32] = bitstream.ASM
	bitstream.viterbi(ends[0][0, 32:], ends[0][1, 32:], bitstream.ASM_END, -1, decoded[0, 32:])
	bitstream.viterbi(ends[1][0], ends[1][1], -1, bitstream.ASM_BEGIN, decoded[1])
	fit = (ends[0] * coded_signs(decoded[0]) - ends[1] * coded_signs(decoded[1])).sum(0)
	change = int(np.argmax(np.cumsum(fit)[:present])) + 1
	found = [part(before, after, change, hole, n, options) for n in range(frames)]
	# Some losses look like nothing but a few other bits, such as one of exactly two symbols. Reed-Solomon corrects 64
	# bytes in a row, so it is enough to try a change at every 32nd
	for n in range(frames):
		first, last = n * FRAME_BITS, (n + 1) * FRAME_BITS
		for cut in range(first, min(last, present) + 1, 8 * options.cuts) if found[n].data is None else ():
			moved = np.r_[decoded[0, :cut], np.zeros(hole, np.uint8), decoded[1, cut:]]
			missing = np.zeros(moved.size, bool)
			missing[cut:cut + hole] = hole > 16
			data, unknown = np.packbits(moved[first:last]), np.packbits(missing[first:last]) != 0
			data[4:] ^= bitstream.RANDOMIZER
			if bitstream.rs_correct_frame(data, unknown, np.zeros(4, int)):
				# The frame itself then tells where exactly it is
				signs = np.zeros((2, 2, present + 6), np.float32)
				for side, offset in enumerate((-first, hole - first)):
					inside = (index + offset >= 32) & (index + offset < FRAME_BITS)
					signs[side][:, inside] = frame_signs(data)[:, index[inside] + offset]
				change = int(np.argmax(np.cumsum((ends[0] * signs[0] - ends[1] * signs[1]).sum(0))[:present])) + 1
				found[n] = part(before, after, change, hole, n, options)
				if found[n].data is not None:
					break
	return found


def part(before, after, change, hole, n, options):
	"""Frame n of a break, with the change after so many bits."""
	first, last = n * FRAME_BITS, (n + 1) * FRAME_BITS
	soft = np.concatenate([before[:, :change], np.zeros((2, hole), np.float32), after[:, change:]], axis=1)
	missing = np.zeros(soft.shape[1], bool)
	missing[max(0, change - 4):change + hole + 4] = True
	kind = f"broken, {hole} bits missing after {change}"
	return solve_frame(soft[:, first:last + 32], np.packbits(missing[first:last]) != 0, options, kind)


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
			for a, b in ((left, middle), (middle, right)) if middle else ():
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


def main():
	parser = argparse.ArgumentParser(description="Decodes a recording of Metop's AHRPT to CADUs")
	parser.add_argument("recording", help="8-bit I and Q, as the HackRF delivers them")
	parser.add_argument("--rate", type=float, default=6e6, help="samples per second")
	parser.add_argument("--start", type=float, default=0, help="seconds")
	parser.add_argument("--seconds", type=float, default=1)
	parser.add_argument("--output", help="writes the good frames, derandomized and corrected")
	arguments = parser.parse_args()
	x = decode.read_cs8(arguments.recording, arguments.start, int(arguments.seconds * arguments.rate), arguments.rate)
	frames = receive(x, arguments.rate)
	good = [frame for frame in frames if frame.data is not None]
	es_n0, errors = np.array([(frame.es_n0, frame.errors) for frame in frames]).reshape(-1, 2).T
	print(f"{len(good)} of {len(frames)} frames good, {sum(frame.kind != 'whole' for frame in frames)} with a break, "
		f"Es/N0 {np.nanmedian(es_n0):.1f} dB, BER {np.nanmean(errors):.1e}")
	if arguments.output:
		np.array([frame.data for frame in good]).tofile(arguments.output)


if __name__ == "__main__":
	main()
