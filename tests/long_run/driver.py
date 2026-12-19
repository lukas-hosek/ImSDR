# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""The driver of the gui-test skill, as the module `gui`. It is a program of its own rather than part of a package."""
import importlib.util
from pathlib import Path

_path = Path(__file__).resolve().parents[2] / ".claude" / "skills" / "gui-test" / "gui.py"
_specification = importlib.util.spec_from_file_location("gui", _path)
gui = importlib.util.module_from_spec(_specification)
_specification.loader.exec_module(gui)
