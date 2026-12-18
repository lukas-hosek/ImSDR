# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""A whole band with one signal of every kind that the radio receives, as a SigMF file.

	.venv/bin/python -m tests.signals.band <path without extension> [--type ci8] [--seconds 10]
"""
import argparse
from dataclasses import dataclass, field

import numpy as np

from . import modulation, rds, sigmf

SAMPLE_RATE = 2_000_000
CENTER_FREQUENCY = 100_000_000
DEFAULT_SECONDS = 10
NOISE_DB = -65 # in the whole span

STATION_NAME = "IMSDR FM"
RADIO_TEXT = "The quick brown fox jumps over the lazy dog, 0123456789."
PROGRAM_ID = 0x2F01


@dataclass(frozen=True)
class Signal:
	"""What a test should find. The level is the total power of the signal, or of its carrier for AM"""
	name: str
	frequency: float # Hz, RF: of the carrier, also for SSB
	level_db: float
	low_edge: float # Hz, from the frequency
	high_edge: float
	# Audio tones in Hz and their amplitude, 1.0 = full modulation. The automatic notch of SSB takes its steady tones
	# away, and its noise reduction weakens them: turn both off to hear them as they are.
	tones: dict = field(default_factory=dict)

	@property
	def offset(self):
		return self.frequency - CENTER_FREQUENCY


WFM = Signal("WFM", 99_400_000, -12, -100_000, 100_000, {"left": 1000, "right": 1700, "amplitude": 0.5})
NFM = Signal("NFM", 99_750_000, -26, -6_250, 6_250, {"tone": 800, "amplitude": 0.6, "ctcss": 88.5})
AM = Signal("AM", 100_100_000, -26, -5_000, 5_000, {"tone": 1100, "amplitude": 0.5})
USB = Signal("USB", 100_200_000, -32, 300, 2_700, {"low": 700, "high": 1900})
LSB = Signal("LSB", 100_300_000, -32, -2_700, -300, {"low": 600, "high": 2100})
CW = Signal("CW", 100_400_000, -32, -250, 250)
SIGNALS = (WFM, NFM, AM, USB, LSB, CW)


def amplitude(level_db):
	return 10 ** (level_db / 20)


def generate_wfm(seconds):
	rate = 250_000
	left, right = (modulation.pre_emphasis(
		modulation.tone(WFM.tones[side], seconds, rate, WFM.tones["amplitude"]), rate, 50e-6)
		for side in ("left", "right"))
	bits = rds.station_bits(int(rds.BIT_RATE * seconds), PROGRAM_ID, STATION_NAME, RADIO_TEXT)
	multiplex = modulation.stereo_multiplex(left, right, rate, bits)
	multiplex = modulation.upsample(multiplex, round(seconds * SAMPLE_RATE))
	return modulation.frequency_modulate(multiplex, SAMPLE_RATE, 75_000)


def generate_nfm(seconds):
	audio = modulation.tone(NFM.tones["tone"], seconds, SAMPLE_RATE, NFM.tones["amplitude"])
	audio += modulation.tone(NFM.tones["ctcss"], seconds, SAMPLE_RATE, 0.12)
	return modulation.frequency_modulate(audio, SAMPLE_RATE, 2_500)


def generate_am(seconds):
	return 1 + modulation.tone(AM.tones["tone"], seconds, SAMPLE_RATE, AM.tones["amplitude"])


def generate_ssb(signal, sign, seconds):
	"""Two equal tones, whose sum has the signal's power"""
	time = np.arange(round(seconds * SAMPLE_RATE)) / SAMPLE_RATE
	return sum(np.exp(sign * 2j * np.pi * frequency * time) for frequency in signal.tones.values()) / np.sqrt(2)


def generate_cw(seconds):
	"""20 words per minute"""
	keying = modulation.morse_keying("CQ TEST ", 0.06, seconds, 10_000)
	return modulation.upsample(keying, round(seconds * SAMPLE_RATE))


def generate(seconds=DEFAULT_SECONDS):
	"""The complex samples of the whole band. seconds should be an even number, so that all tones fit in exactly"""
	parts = (
		(WFM, generate_wfm(seconds)),
		(NFM, generate_nfm(seconds)),
		(AM, generate_am(seconds)),
		(USB, generate_ssb(USB, 1, seconds)),
		(LSB, generate_ssb(LSB, -1, seconds)),
		(CW, generate_cw(seconds)),
	)
	time = np.arange(round(seconds * SAMPLE_RATE)) / SAMPLE_RATE
	random = np.random.default_rng(1)
	band = random.normal(size=len(time)) + 1j * random.normal(size=len(time))
	band *= amplitude(NOISE_DB) / np.sqrt(2)
	for signal, samples in parts:
		band += amplitude(signal.level_db) * samples * np.exp(2j * np.pi * signal.offset * time)
	return band


def annotations(sample_count):
	return [{
		"core:sample_start": 0,
		"core:sample_count": sample_count,
		"core:freq_lower_edge": signal.frequency + signal.low_edge,
		"core:freq_upper_edge": signal.frequency + signal.high_edge,
		"core:label": signal.name,
	} for signal in SIGNALS]


def write(path, data_type="ci8", seconds=DEFAULT_SECONDS):
	samples = generate(seconds)
	return sigmf.write(path, samples, data_type, SAMPLE_RATE, CENTER_FREQUENCY, annotations(len(samples)))


if __name__ == "__main__":
	parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
	parser.add_argument("path")
	parser.add_argument("--type", choices=sigmf.DATA_TYPES, default="ci8")
	parser.add_argument("--seconds", type=int, default=DEFAULT_SECONDS)
	arguments = parser.parse_args()
	print(write(arguments.path, arguments.type, arguments.seconds))
