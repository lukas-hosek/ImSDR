# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""The launcher's entry, as freedesktop.org specifies it"""
import pathlib
import shutil
import subprocess

import pytest

ENTRY = pathlib.Path(__file__).resolve().parent.parent / "data" / "imsdr.desktop"


@pytest.mark.skipif(shutil.which("desktop-file-validate") is None, reason="needs desktop-file-utils")
def test_desktop_entry_is_valid():
	result = subprocess.run(["desktop-file-validate", str(ENTRY)], capture_output=True, text=True)
	# It also prints hints, which don't fail it
	assert result.returncode == 0 and not result.stdout.strip(), result.stdout


def test_desktop_entry_matches_the_window():
	# The window's class is the app id that platform::Window gives SDL, and the icon is installed by that name
	lines = ENTRY.read_text().splitlines()
	assert "StartupWMClass=imsdr" in lines
	assert "Icon=imsdr" in lines
	assert "Exec=imsdr %f" in lines
