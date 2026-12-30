# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""Makes baseband recordings of Metop's AHRPT with known frames, and damages them like a pass, an SDR and a USB
cable."""
import dataclasses

import numba
import numpy as np

from ..reference import bitstream
from ..reference.metop_ahrpt import ROLL_OFF, SYMBOL_RATE, root_raised_cosine

REACH = 10  # symbols on each side of a pulse
STEPS = 512  # of the pulse's table, for each symbol
PULSE = root_raised_cosine(np.arange(-REACH * STEPS, REACH * STEPS + 2) / STEPS, ROLL_OFF)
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
		quantize=True, code=bitstream.AHRPT):
	"""count frames, a multiple of 3. es_n0: dB, or an array of them, spread evenly over the time. offset: Hz. drift:
	Hz/s. linewidth: Hz, of the oscillators' phase noise as a random walk. span: as in narrow(), for 6 MS/s
	only. code: that of another satellite, at the same symbol rate."""
	frames = bitstream.make_cadus(count, rng)
	symbols = bitstream.modulate(frames, code) / np.sqrt(2).astype(np.float32)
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
		x = narrow(x, span)
		if span.startswith("rtl-"):
			new = float(span[4:]) * 1e6
			before = x.size
			x = resample_exactly(x, rate, new)
			rate, per_sample = new, per_sample * before / x.size
	if quantize:
		scale = 30 / np.sqrt(np.mean(np.abs(x) ** 2) / 2)
		x = (np.clip(np.round(x.real * scale), -127, 127) + 1j * np.clip(np.round(x.imag * scale), -127, 127)) / 128
	start = (lead + np.arange(count) * symbols.size / count) / per_sample
	carrier = None if span else (phase % (2 * np.pi)).astype(np.float32)
	return Signal(x.astype(np.complex64), rate, frames, start, carrier=carrier)


# The RTL-SDR with its tuner's filter at 2.8 MHz, from docs/rtl-sdr-investigation.md: the distance from the centre in
# MHz, and the level in dB. What is more than half the rate away folds into the span
RTL_SDR = {
	2.4: ([0, 0.5, 0.91, 1.01, 1.08, 1.2, 1.32, 1.39, 1.49, 1.6, 3],
		[0, -0.3, -1.5, -2.5, -4, -9, -18, -28, -39, -60, -90]),
	2.88: ([0, 0.7, 1.0, 1.09, 1.21, 1.3, 1.44, 1.58, 1.67, 1.79, 3],
		[0, -0.3, -1.5, -2.5, -4.5, -8, -14, -22, -30, -37, -90])}


def narrow(x, span):
	"""x with only what the span lets through, still at the old rate. "rtl-2.4", or a width in MHz for an ideal
	filter."""
	spectrum = np.fft.fft(x)
	frequency = np.fft.fftfreq(x.size, 1 / 6e6)
	if not span.startswith("rtl-"):
		spectrum[np.abs(frequency) > float(span) * 1e6 / 2] = 0
		return np.fft.ifft(spectrum).astype(np.complex64)
	rate = float(span[4:])
	spectrum *= 10 ** (np.interp(np.abs(frequency) / 1e6, *RTL_SDR[rate]) / 20)
	size = round(x.size * rate * 1e6 / 6e6)
	line = np.fft.fftfreq(x.size, 1 / x.size).astype(int)
	folded = np.zeros(x.size, complex)
	np.add.at(folded, ((line + size // 2) % size - size // 2) % x.size, spectrum)
	return np.fft.ifft(folded).astype(np.complex64)


def resample_exactly(x, rate, new_rate):
	"""To a lower rate, for a signal that already fits into it. It is taken as periodic."""
	size = round(x.size * new_rate / rate)
	spectrum = np.fft.fft(x)
	half = size // 2
	kept = np.concatenate([spectrum[:size - half], spectrum[-half:]])
	return (np.fft.ifft(kept) * size / x.size).astype(np.complex64)


def places(signal):
	"""Where each frame begins in the samples that are still there"""
	if signal.kept is None:
		return signal.start
	return np.interp(signal.start, np.arange(signal.kept.size), np.cumsum(signal.kept) - 1.0)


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
