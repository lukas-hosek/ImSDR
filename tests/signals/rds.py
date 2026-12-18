# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""Encodes RDS as in IEC 62106: groups, check words, differential and biphase coding"""
import numpy as np

BIT_RATE = 1187.5
OFFSET_WORDS = {"A": 0x0FC, "B": 0x198, "C": 0x168, "C'": 0x350, "D": 0x1B4}
CHECK_POLYNOMIAL = 0x5B9 # x^10 + x^8 + x^7 + x^5 + x^4 + x^3 + 1
NO_ALTERNATIVE_FREQUENCIES = 0xE0CD


def check_word(information):
	"""The remainder of the 16 information bits, shifted by 10"""
	remainder = information << 10
	for bit in range(25, 9, -1):
		if remainder & (1 << bit):
			remainder ^= CHECK_POLYNOMIAL << (bit - 10)
	return remainder


def group_bits(blocks, version_b=False):
	"""Four 16-bit blocks to 104 bits. In version B, the third block repeats the station's code."""
	bits = []
	for information, offset in zip(blocks, ("A", "B", "C'" if version_b else "C", "D")):
		word = information << 10 | (check_word(information) ^ OFFSET_WORDS[offset])
		bits += [word >> shift & 1 for shift in range(25, -1, -1)]
	return bits


def station_bits(bit_count, program_id, station_name, radio_text, program_type=10, text_flag=0, version_b=False):
	"""Groups 0 (station name) and 2 (radio text) in turn. The text flag changes with each new text."""
	name = station_name.ljust(8).encode("ascii")
	text = radio_text.encode("ascii")
	segment_length = 2 if version_b else 4
	if len(text) < 16 * segment_length:
		text += b"\r"
	text = text.ljust(-(-len(text) // segment_length) * segment_length)
	common = program_type << 5 | int(version_b) << 11
	bits = []
	group = 0
	while len(bits) < bit_count:
		if group % 2 == 0:
			segment = group // 2 % 4
			music = 1 << 3
			third = program_id if version_b else NO_ALTERNATIVE_FREQUENCIES
			bits += group_bits([program_id, common | music | segment, third,
				int.from_bytes(name[2 * segment:2 * segment + 2])], version_b)
		else:
			segment = group // 2 % (len(text) // segment_length)
			characters = text[segment_length * segment:segment_length * (segment + 1)]
			third = program_id if version_b else int.from_bytes(characters[:2])
			bits += group_bits([program_id, 2 << 12 | common | text_flag << 4 | segment,
				third, int.from_bytes(characters[-2:])], version_b)
		group += 1
	return np.array(bits[:bit_count])


def baseband(bits, sample_count):
	"""The shaped biphase signal for all the bits, with a peak of about 1"""
	differential = np.bitwise_xor.accumulate(bits)
	# 16 samples per bit: one pulse per half bit, then the shaping filter of the standard
	samples_per_bit = 16
	pulses = np.zeros(len(bits) * samples_per_bit)
	pulses[samples_per_bit // 4::samples_per_bit] = 2 * differential - 1
	pulses[3 * samples_per_bit // 4::samples_per_bit] = 1 - 2 * differential
	spectrum = np.fft.rfft(pulses)
	frequency = np.fft.rfftfreq(len(pulses), 1 / (samples_per_bit * BIT_RATE))
	cutoff = 2 * BIT_RATE
	spectrum *= np.where(frequency <= cutoff, np.cos(np.pi / 2 * np.minimum(frequency / cutoff, 1)), 0)
	resampled = np.zeros(sample_count // 2 + 1, complex)
	resampled[:min(len(spectrum), len(resampled))] = spectrum[:len(resampled)]
	signal = np.fft.irfft(resampled, sample_count)
	return signal / np.abs(signal).max()
