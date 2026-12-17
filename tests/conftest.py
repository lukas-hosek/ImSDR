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
LLVMPIPE = Path("/usr/share/vulkan/icd.d/lvp_icd.json")


def tool(name):
	"""The command that runs one of the tools in tests/tools/"""
	# CTest sets the variable, to test the build that it belongs to. It is empty if the tool can't be used there.
	return shlex.split(os.environ.get(name.upper(), str(ROOT / "build" / "tests" / name)))


def run_tool(name, routine, samples, arguments, environment=None):
	command = [*tool(name), routine, *(f"{name}={value}" for name, value in arguments.items())]
	return subprocess.run(command, input=np.ascontiguousarray(samples).tobytes(), capture_output=True, env=environment,
		timeout=120)


@pytest.fixture(scope="session")
def run_dsp():
	"""Runs one of ImSDR's DSP routines over an array, see tests/tools/DspTool.cpp"""
	def run(routine, samples, output_type, **arguments):
		result = run_tool("imsdr_dsp_tool", routine, samples, arguments)
		assert result.returncode == 0, result.stderr.decode()
		return np.frombuffer(result.stdout, output_type)
	return run


@pytest.fixture(scope="session", params=["gpu", "llvmpipe"])
def run_gpu(request):
	"""Runs a routine on the GPU, see tests/tools/GpuTool.cpp. Every test runs on the best GPU, and once more with
	llvmpipe, a driver that calculates everything on the CPU"""
	if not tool("imsdr_gpu_tool"):
		pytest.skip("not in this build")
	environment = dict(os.environ)
	if request.param == "llvmpipe":
		environment["VK_DRIVER_FILES"] = str(LLVMPIPE)
	name = run_tool("imsdr_gpu_tool", "name", b"", {}, environment)
	if name.returncode != 0 or (request.param == "llvmpipe" and b"llvmpipe" not in name.stdout):
		pytest.skip(f"no Vulkan driver: {name.stderr.decode().strip()}")

	def run(routine, samples, output_type, **arguments):
		result = run_tool("imsdr_gpu_tool", routine, samples, arguments, environment)
		assert result.returncode == 0, result.stderr.decode()
		# The messages of Vulkan's validation layer
		assert result.stderr == b"", result.stderr.decode()
		return np.frombuffer(result.stdout, output_type)
	return run


@pytest.fixture(scope="session")
def band_file(tmp_path_factory):
	"""The metadata file of a generated band with one signal of every kind"""
	return band.write(tmp_path_factory.mktemp("band") / "band", "ci16_le")
