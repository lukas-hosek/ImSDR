# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""Makes baseband recordings of Metop's AHRPT with known frames, and damages them like a pass, an SDR and a USB
cable."""
import dataclasses
import sys
from pathlib import Path

import numba
import numpy as np

import decode

sys.path.insert(0, str(Path(__file__).parents[3]))
from tests.reference import bitstream

SYMBOL_RATE = decode.SYMBOL_RATE
REACH = 10  # symbols on each side of a pulse
STEPS = 512  # of the pulse's table, for each symbol
PULSE = decode.root_raised_cosine(np.arange(-REACH * STEPS, REACH * STEPS + 2) / STEPS, decode.ROLL_OFF)
PULSE = PULSE.astype(np.float32)


@numba.njit(parallel=True, fastmath=True, cache=True)
def _shape(symbols, position):
	"""The signal at the given positions, in symbols."""
	out = np.empty(position.size, np.complex64)
	for n in numba.prange(position.size):
		p = position[n]
		first = int(np.floor(p)) - REACH + 1
		value = 0j
		for k in range(first, first + 2 * REACH):
			if 0 <= k < symbols.size:
				x = (p - k + REACH) * STEPS
				i = int(x)
				f = np.float32(x - i)
				value += symbols[k] * (PULSE[i] * (1 - f) + PULSE[i + 1] * f)
		out[n] = value
	return out


@dataclasses.dataclass
class Signal:
	"""x: the samples. frames: the CADUs that were sent, not randomized. start: the sample at which each begins, as if
	none had been dropped. kept: which of the original samples are still there, or None for all."""
	x: np.ndarray
	rate: float
	frames: np.ndarray
	start: np.ndarray
	kept: np.ndarray | None = None
	carrier: np.ndarray | None = None  # its phase at every original sample


def transmit(count, rng, rate=6e6, es_n0=10.0, offset=20e3, drift=-341.0, clock_ppm=5.0, linewidth=0.0, span=None,
		quantize=True):
	"""count frames, a multiple of 3. es_n0: dB, or an array of them, spread evenly over the time. offset: Hz. drift:
	Hz/s. linewidth: Hz, of the oscillators' phase noise as a random walk. span: as in narrow_span.narrow(), for 6 MS/s
	only."""
	frames = bitstream.make_cadus(count, rng)
	symbols = bitstream.modulate(frames) / np.sqrt(2).astype(np.float32)
	per_sample = SYMBOL_RATE * (1 + clock_ppm * 1e-6) / rate
	lead = rng.random() * 20 + 40
	size = int((symbols.size + 2 * lead) / per_sample)
	n = np.arange(size)
	x = _shape(symbols, n * per_sample - lead)
	phase = 2 * np.pi * (offset / rate * n + drift / 2 * (n / rate) ** 2) + rng.random() * 7
	if linewidth:
		phase += np.cumsum(rng.normal(size=size)) * np.sqrt(2 * np.pi * linewidth / rate)
	x *= np.exp(1j * phase).astype(np.complex64)
	level = np.interp(n / size, np.linspace(0, 1, np.size(es_n0)), np.atleast_1d(es_n0))
	# The noise stays, and the signal changes. Es is 1, and there are rate / SYMBOL_RATE samples in a symbol
	x *= (10 ** (level / 20)).astype(np.float32)
	sigma = np.sqrt(rate / SYMBOL_RATE / 2)
	noise = rng.standard_normal(size, np.float32) + 1j * rng.standard_normal(size, np.float32)
	x += (noise * sigma).astype(np.complex64)
	if span:
		import narrow_span
		x = narrow_span.narrow(x, span)
		if span.startswith("rtl-"):
			new = float(span[4:]) * 1e6
			before = x.size
			x = resample_exactly(x, rate, new)
			rate, per_sample = new, per_sample * before / x.size
	if quantize:
		scale = 30 / np.sqrt(np.mean(np.abs(x) ** 2) / 2)
		x = (np.clip(np.round(x.real * scale), -127, 127) + 1j * np.clip(np.round(x.imag * scale), -127, 127)) / 128
	start = (lead + np.arange(count) * bitstream.CADU_BITS * 2 / 3) / per_sample
	carrier = None if span else (phase % (2 * np.pi)).astype(np.float32)
	return Signal(x.astype(np.complex64), rate, frames, start, carrier=carrier)


def resample_exactly(x, rate, new_rate):
	"""To a lower rate, for a signal that already fits into it. It is taken as periodic."""
	size = round(x.size * new_rate / rate)
	spectrum = np.fft.fft(x)
	half = size // 2
	kept = np.concatenate([spectrum[:size - half], spectrum[-half:]])
	return (np.fft.ifft(kept) * size / x.size).astype(np.complex64)


def drop(signal, losses):
	"""Without some samples. losses: (first sample, count), counted in the signal before any loss."""
	kept = np.ones(signal.x.size, bool)
	for first, count in losses:
		kept[first:first + count] = False
	return dataclasses.replace(signal, x=signal.x[kept], kept=kept)


def random_losses(size, every, counts, rng):
	"""Losses at random places, one for every so many samples on average, each of one of the counts."""
	number = rng.poisson(size / every)
	return [(int(first), int(rng.choice(counts))) for first in np.sort(rng.integers(0, size, number))]


def score(signal, decoded):
	"""Which of the sent frames were decoded, and how many of the decoded ones were never sent."""
	sent = {frame.tobytes(): i for i, frame in enumerate(signal.frames)}
	good = np.zeros(len(signal.frames), bool)
	wrong = 0
	for frame in decoded:
		i = sent.get(frame.tobytes())
		if i is None:
			wrong += 1
		else:
			good[i] = True
	return good, wrong


def decode_ideally(signal, rounds=1):
	"""What a receiver gets that knows the place and the phase of every symbol, and which samples are missing. rounds:
	more than one also uses the codewords that are solved already to solve the others."""
	import anchors
	import loops
	x = signal.x
	if signal.kept is not None:
		x = np.zeros(signal.kept.size, np.complex64)
		x[signal.kept] = signal.x
	x = x * np.exp(-1j * signal.carrier).astype(np.complex64)
	options = anchors.Options(rounds=rounds)
	bank = loops.filter_bank(signal.rate)
	per_bit = (signal.start[-1] - signal.start[0]) / (len(signal.start) - 1) / bitstream.CADU_BITS
	good = np.zeros(len(signal.frames), bool)
	for k in range(len(signal.frames) - 1):
		shift = 2 * k % 3
		position = signal.start[k] + (np.arange(5500) * 1.5 - shift) * per_bit
		y = loops.sample(x, bank, position)
		unknown = np.zeros(bitstream.CADU_BITS, bool)
		if signal.kept is not None:
			missing = ~signal.kept[np.clip(position.astype(int), 0, signal.kept.size - 1)]
			y[missing] = 0
			bit = np.arange(bitstream.CADU_BITS) + shift
			unknown = missing[bit // 3 * 2 + (bit % 3 > 0)]
		soft = anchors.soft_bits(y, shift, bitstream.CADU_BITS + 32)
		frame = anchors.solve_frame(soft, np.packbits(unknown) != 0, options)
		good[k] = frame.data is not None and np.array_equal(frame.data, signal.frames[k])
	return good
