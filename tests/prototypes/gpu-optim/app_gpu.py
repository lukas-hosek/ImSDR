# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""Measures what the whole app costs the GPU while it plays a recording, on the user's own display: in a nested one,
showing the frames would cost more than the app itself. Needs the settings of the kernel in README.md.

	.venv/bin/python tests/prototypes/gpu-optim/app_gpu.py <x.sigmf-meta> [--sizes 16384 65536] [--binary build/imsdr]
"""
import argparse
import contextlib
import json
import os
import pathlib
import re
import subprocess
import sys
import time

ROOT = pathlib.Path(__file__).resolve().parents[3]
GUI = [sys.executable, str(ROOT / ".claude/skills/gui-test/gui.py")]
SESSION = ROOT / "build/gui-test/config/imsdr/session.json"
EVENTS = {"MHz": "i915/actual-frequency/", "GPU J": "power/energy-gpu/", "package J": "power/energy-pkg/",
	"read MiB": "uncore_imc/data_reads/", "written MiB": "uncore_imc/data_writes/"}


def gui(*arguments, **environment):
	return subprocess.run([*GUI, *map(str, arguments)], check=True, text=True, capture_output=True,
		env={**os.environ, **environment}).stdout


def busy(pid):
	"""The ns that the GPU has worked for the process, which may have it open more than once"""
	clients = {}
	for path in pathlib.Path(f"/proc/{pid}/fdinfo").iterdir():
		with contextlib.suppress(OSError):
			text = path.read_text()
			if engine := re.search(r"drm-engine-render:\s*(\d+)", text):
				clients[re.search(r"drm-client-id:\s*(\d+)", text)[1]] = int(engine[1])
	return sum(clients.values())


def cpu_time(pid):
	fields = pathlib.Path(f"/proc/{pid}/stat").read_text().rsplit(")", 1)[1].split()
	return (int(fields[11]) + int(fields[12])) / os.sysconf("SC_CLK_TCK")


def set_up(size):
	session = json.loads(SESSION.read_text())
	session["window"].update(width=1440, height=900, isMaximized=False)
	session["view"]["spectrum"]["transform"].update(size=size, lineRate=25)
	session["view"]["spectrum"].update(averagedLines=4, linesPerRow=1)
	session["receiver"]["demodulators"] = []
	SESSION.write_text(json.dumps(session))


def measure(pid, seconds):
	before, cpu, start = busy(pid), cpu_time(pid), time.monotonic()
	perf = subprocess.run(["perf", "stat", "-a", "-x;", *(word for event in EVENTS.values() for word in ("-e", event)),
		"sleep", str(seconds)], capture_output=True, text=True, env={**os.environ, "LC_ALL": "C"}).stderr
	elapsed = time.monotonic() - start
	values = {"GPU %": (busy(pid) - before) / elapsed / 1e7, "CPU %": (cpu_time(pid) - cpu) / elapsed * 100}
	for name, event in EVENTS.items():
		value = float(re.search(rf"^([\d.]+);[^;]*;{re.escape(event)}", perf, re.M)[1])
		unit = 1.048576e-3 if "MiB" in name else 1
		values[name.replace(" J", " W").replace("MiB", "GB/s")] = value / elapsed * unit
	return values


def main():
	parser = argparse.ArgumentParser(description=__doc__)
	parser.add_argument("recording", type=pathlib.Path)
	parser.add_argument("--sizes", type=int, nargs="+", default=[1024, 16384, 65536, 262144])
	parser.add_argument("--binary", type=pathlib.Path, default=ROOT / "build/imsdr")
	parser.add_argument("--fill", type=float, default=25, help="seconds until the waterfall is full")
	parser.add_argument("--seconds", type=float, default=10)
	parser.add_argument("--shot", type=pathlib.Path)
	parser.add_argument("--trace", type=pathlib.Path, help="a folder for the driver's list of all dispatches and draws")
	parser.add_argument("--first-frame", type=int, default=1500, help="of the 120 in the list")
	options = parser.parse_args()
	saved = SESSION.read_text()
	try:
		for size in options.sizes:
			set_up(size)
			environment = {"GUI_TEST_BINARY": str(options.binary.resolve())}
			if options.trace:
				# The frames are the display's, 60 per second
				environment["INTEL_MEASURE"] = (f"draw,file={options.trace.resolve()}/{size}.csv,"
					f"start={options.first_frame},count=120,batch_size=16384,buffer_size=262144")
			pid = int(re.search(r"pid (\d+)", gui("start", "--native", "--", options.recording.resolve(),
				**environment))[1])
			try:
				gui("click", 30, 25, **environment)
				gui("move", 700, 860, **environment)
				time.sleep(options.fill)
				values = measure(pid, options.seconds)
				if options.shot:
					gui("shot", options.shot.with_stem(f"{options.shot.stem}-{size}"), **environment)
				print(f"{size:7}  " + "  ".join(f"{name} {value:.2f}" for name, value in values.items()), flush=True)
			finally:
				gui("stop", **environment)
	finally:
		SESSION.write_text(saved)


if __name__ == "__main__":
	main()
