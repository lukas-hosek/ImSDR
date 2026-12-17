# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""Reads recordings written by Python with ImSDR's own reader"""
import numpy as np
import pytest

from .signals import sigmf


@pytest.mark.parametrize("data_type", sigmf.DATA_TYPES)
def test_every_data_type_reads_back(run_dsp, tmp_path, data_type):
	samples = 0.9 * np.exp(1j * np.linspace(0, 50, 10_001))
	path = sigmf.write(tmp_path / "recording", samples, data_type, 1_000_000, 100_000_000)
	data = run_dsp("read_sigmf", np.empty(0), np.uint8, path=path, block=4096)
	assert data.tobytes() == sigmf.to_bytes(samples, data_type)
