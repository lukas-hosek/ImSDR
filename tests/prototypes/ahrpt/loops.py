# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""A receiver for Metop's AHRPT as in the textbooks: feedback loops for the timing and the carrier, a Viterbi decoder
that runs all the time, and a search for the sync marker in its output. It is here to be compared with anchors.py."""
import sys
from pathlib import Path

import numba
import numpy as np

import anchors
import decode

sys.path.insert(0, str(Path(__file__).parents[3]))
from tests.reference import bitstream

STEPS = 128  # positions of the matched filter between two samples


def filter_bank(rate):
	"""Matched filters for a position that is 0 to 1 sample after the middle one."""
	reach = int(np.ceil(8 * rate / decode.SYMBOL_RATE))
	taps = np.arange(-reach, reach + 1)
	bank = np.array([decode.root_raised_cosine((taps - f / STEPS) * decode.SYMBOL_RATE / rate, decode.ROLL_OFF)
		for f in range(STEPS + 1)], np.float32)
	return bank * np.float32(decode.SYMBOL_RATE / rate)


@numba.njit(parallel=True, fastmath=True, cache=True)
def sample(x, bank, positions):
	"""The matched filter's output at any positions. Outside of x it is 0."""
	reach = bank.shape[1] // 2
	out = np.zeros(positions.size, np.complex64)
	for n in numba.prange(positions.size):
		index = int(np.floor(positions[n]))
		if index - reach < 0 or index + reach >= x.size:
			continue
		taps = bank[int((positions[n] - index) * STEPS + 0.5)]
		value = 0j
		for k in range(2 * reach + 1):
			value += x[index - reach + k] * taps[k]
		out[n] = value
	return out


def loop_gains(bandwidth, detector_gain, damping=0.707):
	"""Of a loop that is updated once a symbol. bandwidth: its noise bandwidth, as a share of the symbol rate."""
	theta = bandwidth / (damping + 0.25 / damping)
	scale = 1 + 2 * damping * theta + theta * theta
	return 4 * damping * theta / scale / detector_gain, 4 * theta * theta / scale / detector_gain


@numba.njit(fastmath=True, cache=True)
def _track(x, bank, per_symbol, carrier, timing_gains, carrier_gains):
	"""Symbols, and the sample at which each was taken. carrier: radians per sample."""
	reach = bank.shape[1] // 2
	size = int(x.size / per_symbol * 1.01) + 10
	out, where = np.empty(size, np.complex64), np.empty(size, np.float64)
	position, step = reach + 1.0, per_symbol
	phase, turn = 0.0, carrier
	level = 0.0
	for i in range(reach, reach + 2000):
		level += abs(x[i]) ** 2 / 2000
	previous = 0j
	count = 0
	while position + step + reach + 2 < x.size and count < size:
		pair = np.zeros(2, np.complex64)
		for half in range(2):
			p = position - step / 2 * (1 - half)
			index = int(np.floor(p))
			taps = bank[int((p - index) * STEPS + 0.5)]
			value = 0j
			for k in range(-reach, reach + 1):
				if 0 <= index + k:
					value += x[index + k] * taps[k + reach]
			pair[half] = value * np.exp(-1j * (phase - turn * step / 2 * (1 - half)))
		middle, y = pair[0], pair[1]
		level += (abs(y) ** 2 - level) * 0.002
		gain = 1 / np.sqrt(level + 1e-20)
		y, middle = y * gain, middle * gain
		error = ((previous - y) * np.conj(middle)).real
		error = min(max(error, -1.0), 1.0)
		previous = y
		step = min(max(step + timing_gains[1] * error * per_symbol, per_symbol * (1 - 2e-4)), per_symbol * (1 + 2e-4))
		advance = step + timing_gains[0] * error * per_symbol
		wrong = ((1 if y.real > 0 else -1) * y.imag - (1 if y.imag > 0 else -1) * y.real) / np.sqrt(2.0)
		turn += carrier_gains[1] * wrong / per_symbol
		phase += turn * advance + carrier_gains[0] * wrong
		out[count], where[count] = y, position
		count += 1
		position += advance
	return out[:count], where[:count]


def track(x, rate, timing_bandwidth=1e-3, carrier_bandwidth=2e-3, carrier=None):
	per_symbol = rate / decode.SYMBOL_RATE
	if carrier is None:
		carrier = decode.strongest_line(x[:1 << 20] ** 4, rate, 0, 4 * 80e3) / 4
	# The gain of the Gardner detector for a roll-off of 0.6, measured, is 1.74 for one symbol
	return _track(x, filter_bank(rate), per_symbol, 2 * np.pi * carrier / rate,
		loop_gains(timing_bandwidth, 1.74), loop_gains(carrier_bandwidth, 1.0))


def decode_stream(y, solver=False, block=4096):
	"""Frames that Reed-Solomon accepts. The case of phase and puncturing is chosen afresh for every block, with some
	inertia: that is the quickest that a decoder can notice a slip. solver: each frame that is found gets the rounds and
	the checks of anchors.py, so that only the ways to find the symbols differ."""
	cases = [(turns, shift) for turns in (0, 1) for shift in (0, 1)]
	streams, scores, inputs = [], [], []
	for turns, shift in cases:
		c1, c2 = decode.depuncture((y * 1j ** turns).astype(np.complex64), shift)
		c1, c2 = c1.astype(np.float32), c2.astype(np.float32)
		bits = np.empty(c1.size, np.uint8)
		bitstream.viterbi(c1, c2, -1, -1, bits)
		again = bitstream.encode(bits)
		wrong = ((c1 * (1 - 2.0 * again[0]) < 0).astype(int) + (c2 * (1 - 2.0 * again[1]) < 0))
		blocks = c1.size // (block * 3 // 2)
		scores.append(wrong[:blocks * block * 3 // 2].reshape(blocks, -1).sum(1))
		streams.append(bits)
		inputs.append(np.stack([c1, c2]) if solver else None)
	blocks = min(len(s) for s in scores)
	scores = np.array([s[:blocks] for s in scores])
	current, choice = int(scores[:, 0].argmin()), np.empty(blocks, int)
	for b in range(blocks):
		best = int(scores[:, b].argmin())
		if scores[best, b] < 0.8 * scores[current, b]:
			current = best
		choice[b] = current
	# Every marker with up to 4 wrong bits in either polarity begins a frame
	frames, good = [], []
	step = block * 3 // 2
	edges = np.flatnonzero(np.diff(choice)) + 1
	for first, last in zip(np.r_[0, edges], np.r_[edges, blocks]):
		bits = streams[choice[first]][first * step:(last * step)]
		if bits.size < bitstream.CADU_BITS:
			continue
		match = np.correlate(2.0 * bits - 1, 2.0 * bitstream.ASM - 1, "valid")
		for start in np.flatnonzero(np.abs(match) >= 24):
			if start + bitstream.CADU_BITS > bits.size:
				continue
			if solver:
				at = first * step + start
				soft = np.zeros((2, bitstream.CADU_BITS + 32), np.float32)
				received = inputs[choice[first]][:, at:at + soft.shape[1]]
				soft[:, :received.shape[1]] = received * np.sign(match[start])
				frame = anchors.solve_frame(soft, np.zeros(1024, bool), anchors.Options())
				if frame.data is not None:
					good.append(frame.data)
			else:
				frames.append(np.packbits(bits[start:start + bitstream.CADU_BITS] ^ (match[start] < 0)))
	corrected = np.zeros(4, int)
	for frame in (bitstream.randomize(np.array(frames)) if frames else []):
		if bitstream.rs_correct_frame(frame, np.zeros(1024, bool), corrected):
			frame[:4] = np.frombuffer(bytes.fromhex("1ACFFC1D"), np.uint8)
			good.append(frame)
	return good


def receive(x, rate, solver=False, **bandwidths):
	y, _ = track(x, rate, **bandwidths)
	return decode_stream(y, solver)
