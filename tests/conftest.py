# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""Fixtures for all Python tests"""
import os
import shlex
import subprocess
from pathlib import Path

import numpy as np
import pytest

from .signals import band

ROOT = Path(__file__).resolve().parents[1]
# CTest sets it, to test the build that it belongs to
DSP_TOOL = shlex.split(os.environ.get("IMSDR_DSP_TOOL", str(ROOT / "build" / "tests" / "imsdr_dsp_tool")))


@pytest.fixture(scope="session")
def run_dsp():
	"""Runs one of ImSDR's DSP routines over an array, see tests/tools/DspTool.cpp"""
	def run(routine, samples, output_type, **arguments):
		command = [*DSP_TOOL, routine, *(f"{name}={value}" for name, value in arguments.items())]
		result = subprocess.run(command, input=np.ascontiguousarray(samples).tobytes(), capture_output=True)
		assert result.returncode == 0, result.stderr.decode()
		return np.frombuffer(result.stdout, output_type)
	return run


@pytest.fixture(scope="session")
def band_file(tmp_path_factory):
	"""The metadata file of a generated band with one signal of every kind"""
	return band.write(tmp_path_factory.mktemp("band") / "band", "ci16_le")
