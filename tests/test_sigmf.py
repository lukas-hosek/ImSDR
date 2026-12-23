# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""Reads recordings written by Python with ImSDR's own reader"""
import numpy as np
import pytest

from .signals import sigmf

SATDUMP_EXTENSIONS = {
	"ci8": ("s8", "cs8"),
	"cu8": ("u8", "cu8"),
	"ci16_le": ("s16", "cs16"),
	"cf32_le": ("f32", "cf32"),
}


@pytest.mark.parametrize("data_type", sigmf.DATA_TYPES)
def test_every_data_type_reads_back(run_dsp, tmp_path, data_type):
	samples = 0.9 * np.exp(1j * np.linspace(0, 50, 10_001))
	path = sigmf.write(tmp_path / "recording", samples, data_type, 1_000_000, 100_000_000)
	data = run_dsp("read_recording", np.empty(0), np.uint8, path=path, block=4096)
	assert data.tobytes() == sigmf.to_bytes(samples, data_type)

	# As SatDump writes the same samples, before its version 1.2 and since
	for extension in SATDUMP_EXTENSIONS[data_type]:
		raw_path = tmp_path / f"2026-04-18_08-42-10_1000000SPS_100000000Hz.{extension}"
		raw_path.write_bytes(sigmf.to_bytes(samples, data_type))
		assert np.array_equal(run_dsp("read_recording", np.empty(0), np.uint8, path=raw_path, block=4096), data)
