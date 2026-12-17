# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""Checks the signal generator and the DSP tool, on which the other tests rely"""
import numpy as np
import pytest

from .signals import band, rds, sigmf


class Spectrum:
	"""One FFT over the whole file"""

	def __init__(self, samples):
		self.power = np.abs(np.fft.fft(samples) / len(samples)) ** 2
		self.frequency = np.fft.fftfreq(len(samples), 1 / band.SAMPLE_RATE)

	def _between(self, offset, low, high):
		return (self.frequency >= offset + low) & (self.frequency <= offset + high)

	def power_db(self, offset, low, high):
		"""The power between two edges, given in Hz from the offset"""
		return 10 * np.log10(self.power[self._between(offset, low, high)].sum())

	def strongest(self, offset, low, high):
		between = self._between(offset, low, high)
		return self.frequency[between][np.argmax(self.power[between])]


@pytest.fixture(scope="module")
def spectrum(band_file):
	return Spectrum(sigmf.read(band_file)[0])


def test_dsp_tool_copies(run_dsp):
	data = np.arange(10_001, dtype=np.float32)
	assert np.array_equal(run_dsp("copy", data, np.float32, block=4096), data)


@pytest.mark.parametrize("signal", [s for s in band.SIGNALS if s is not band.CW], ids=lambda s: s.name)
def test_signal_level(spectrum, signal):
	# The sidebands of AM add to the carrier
	expected = signal.level_db
	if signal is band.AM:
		expected += 10 * np.log10(1 + signal.tones["amplitude"] ** 2 / 2)
	assert spectrum.power_db(signal.offset, signal.low_edge, signal.high_edge) == pytest.approx(expected, abs=0.1)


@pytest.mark.parametrize("frequency", [band.AM.offset, band.USB.offset + 700, band.USB.offset + 1900,
	band.LSB.offset - 600, band.LSB.offset - 2100, band.CW.offset])
def test_tones_are_where_they_should_be(spectrum, frequency):
	assert spectrum.strongest(frequency, -300, 300) == frequency


def test_wrong_sideband_is_empty(spectrum):
	assert spectrum.power_db(band.USB.offset, -2700, -300) < band.USB.level_db - 50
	assert spectrum.power_db(band.LSB.offset, 300, 2700) < band.LSB.level_db - 50


def test_noise_level(spectrum):
	assert spectrum.power_db(0, 600_000, 700_000) == pytest.approx(band.NOISE_DB - 10 * np.log10(20), abs=0.5)


def test_annotations_and_center(band_file):
	_, meta = sigmf.read(band_file)
	assert meta["captures"][0]["core:frequency"] == band.CENTER_FREQUENCY
	assert [a["core:label"] for a in meta["annotations"]] == [s.name for s in band.SIGNALS]


@pytest.mark.parametrize("data_type, tolerance", [("ci8", 1 / 256), ("cu8", 1 / 256), ("ci16_le", 1 / 65536),
	("cf32_le", 1e-7)])
def test_data_types_round_trip(data_type, tolerance):
	original = 0.9 * np.exp(1j * np.linspace(0, 50, 1000))
	difference = sigmf.from_bytes(sigmf.to_bytes(original, data_type), data_type) - original
	assert max(np.abs(difference.real).max(), np.abs(difference.imag).max()) <= tolerance


def test_rds_check_words():
	"""Each block, with its offset word, leaves the syndrome that the standard lists for it"""
	syndromes = {"A": 0x3D8, "B": 0x3D4, "C": 0x25C, "D": 0x258}
	parity_rows = [1 << (9 - i) for i in range(10)] + [0x2DC, 0x16E, 0x0B7, 0x287, 0x39F, 0x313, 0x355, 0x376, 0x1BB,
		0x201, 0x3DC, 0x1EE, 0x0F7, 0x2A7, 0x38F, 0x31B]
	bits = np.array(rds.group_bits([0x2F01, 0x0548, 0xE0CD, 0x494D])).reshape(4, 26)
	for block, expected in zip(bits, syndromes.values()):
		syndrome = 0
		for bit, row in zip(block, parity_rows):
			syndrome ^= row if bit else 0
		assert syndrome == expected
