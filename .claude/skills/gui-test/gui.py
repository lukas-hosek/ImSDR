#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""Launch, drive and screenshot ImSDR on an X11 display: a nested one of its own, or the user's with `start --native`.

Coordinates are pixels relative to the window's content, the same as in a full `shot`.
GUI_TEST_BINARY and GUI_TEST_TITLE point it at another app. It uses python-xlib and PIL rather than xwd, whose
pixels come out garbled on an NVIDIA X server.
"""
import argparse
import json
import os
import signal
import subprocess
import sys
import time
from pathlib import Path

from PIL import Image, ImageChops, ImageGrab
from Xlib import X, XK, display, protocol
from Xlib.ext import xtest

USER_DISPLAY = os.environ.get("DISPLAY", ":0")
ROOT = Path(__file__).resolve().parents[3]
BINARY = Path(os.environ.get("GUI_TEST_BINARY") or ROOT / "build" / "imsdr").resolve()
TITLE = os.environ.get("GUI_TEST_TITLE", "ImSDR")
WORK_DIR = ROOT / "build" / "gui-test"
PID_FILE = WORK_DIR / "app.pid"
LOG_FILE = WORK_DIR / "app.log"
# Where `start` launched the app, for the commands that follow
DISPLAY_FILE = WORK_DIR / "display.json"
NESTED_DISPLAY_SCRIPT = Path(__file__).resolve().with_name("nested_display.py")
NESTED_SCREEN_SIZE = (1600, 1000)
# What Xephyr passes on from the user's pointer and keys. It would get in the way of a click when they cross its window.
NESTED_HOST_DEVICES = ("Xephyr virtual mouse", "Xephyr virtual keyboard")
# The app's saved state goes here, so a test never reads or changes the user's own ~/.config/imsdr
CONFIG_DIR = WORK_DIR / "config"
# The app's home, so that recordings land in its ImSDR/Recordings rather than in the user's
HOME_DIR = WORK_DIR / "home"
# ImGui reads input once per frame; held this long, a press and its release land in different frames
INPUT_HOLD_S = 0.05
BUTTONS = {"left": 1, "middle": 2, "right": 3}
WHEEL_UP, WHEEL_DOWN = 4, 5
# Screensavers that tell over D-Bus whether they are on: Cinnamon's, GNOME's and the freedesktop one
SCREENSAVERS = [
	("org.cinnamon.ScreenSaver", "/org/cinnamon/ScreenSaver"),
	("org.gnome.ScreenSaver", "/org/gnome/ScreenSaver"),
	("org.freedesktop.ScreenSaver", "/org/freedesktop/ScreenSaver"),
]


def is_screen_locked():
	"""While it is, a shot would capture the lock screen, and keys would go into its password field"""
	for name, path in SCREENSAVERS:
		try:
			reply = subprocess.run(["dbus-send", "--session", f"--dest={name}", "--print-reply", path,
				f"{name}.GetActive"], capture_output=True, text=True, timeout=2)
		except (OSError, subprocess.TimeoutExpired):
			continue
		if reply.returncode == 0 and "boolean true" in reply.stdout:
			return True
	return False


def start_nested_display(log_path, title):
	"""Runs Xephyr, an X server that shows its screen in a minimized window, so that the app needs neither the user's
	pointer nor their screen. Vulkan works in it on the real GPU. Returns the display's name and the PID."""
	width, height = NESTED_SCREEN_SIZE
	with open(log_path, "w") as log:
		holder = subprocess.Popen([sys.executable, NESTED_DISPLAY_SCRIPT, title, str(width), str(height)],
			stdout=subprocess.PIPE, stderr=log, text=True, start_new_session=True)
	server, number = (holder.stdout.readline().strip() for _ in range(2))
	if not number:
		raise RuntimeError(f"Xephyr doesn't start; see {log_path}")
	name, server = f":{number}", int(server)
	time.sleep(1)
	try:
		for device in NESTED_HOST_DEVICES:
			subprocess.run(["xinput", "disable", device], check=True, env={**os.environ, "DISPLAY": name})
	except (OSError, subprocess.CalledProcessError):
		stop_nested_display(server)
		raise
	return name, server


def stop_nested_display(pid):
	for _ in range(100):
		try:
			# The PID may have been reused by some other program since
			if Path(os.readlink(f"/proc/{pid}/exe")).name != "Xephyr":
				return
			os.kill(pid, signal.SIGTERM)
		except OSError:
			return # it has ended
		time.sleep(0.1)


def used_display():
	"""The name of the display on which `start` launched the app, and the PID of its server if it is a nested one"""
	try:
		used = json.loads(DISPLAY_FILE.read_text())
		return used["name"], used["server"]
	except OSError:
		return USER_DISPLAY, None


def leave_display():
	_, server = used_display()
	if server is not None:
		stop_nested_display(server)
	DISPLAY_FILE.unlink(missing_ok=True)


class Window:
	"""The app's window, with the input that can be sent to it"""

	def __init__(self, display_name):
		self._display = display.Display(display_name)
		self._root = self._display.screen().root
		self._window = None

	def _has_window_manager(self):
		"""A nested X server, such as Xephyr, has none"""
		check = self._root.get_full_property(self._display.intern_atom("_NET_SUPPORTING_WM_CHECK"), X.AnyPropertyType)
		return check is not None

	def _top_level_windows(self):
		if not self._has_window_manager():
			return [window for window in self._root.query_tree().children
				if window.get_attributes().map_state == X.IsViewable]
		clients = self._root.get_full_property(self._display.intern_atom("_NET_CLIENT_LIST"), X.AnyPropertyType)
		return [self._display.create_resource_object("window", client) for client in (clients.value if clients else [])]

	def find(self):
		"""Looks for a top-level window titled exactly TITLE: an editor with the project open only contains it"""
		self._window = None
		for window in self._top_level_windows():
			name = window.get_full_property(self._display.intern_atom("_NET_WM_NAME"), 0)
			title = name.value.decode("utf-8", "replace") if name else window.get_wm_name()
			if title == TITLE:
				self._window = window
		return self._window is not None

	def require(self):
		"""Finds the window `start` opened. Never drives an instance that the user started"""
		if owned_pid() is None:
			sys.exit("no app started by gui.py runs; run `gui.py start` first")
		if not self.find():
			sys.exit(f"no {TITLE} window; see {LOG_FILE}")
		return self

	def geometry(self):
		"""x, y of the content on the screen, then its width and height"""
		size = self._window.get_geometry()
		origin = self._window.translate_coords(self._root, 0, 0)
		return -origin.x, -origin.y, size.width, size.height

	def _ask_window_manager(self, message, data):
		event = protocol.event.ClientMessage(
			window=self._window, client_type=self._display.intern_atom(message), data=(32, data))
		self._root.send_event(event, event_mask=X.SubstructureRedirectMask | X.SubstructureNotifyMask)
		self._display.sync()

	def activate(self):
		"""Raises and focuses it, so shots show it uncovered and input doesn't land in another app"""
		if self._has_window_manager():
			self._ask_window_manager("_NET_ACTIVE_WINDOW", [2, X.CurrentTime, 0, 0, 0])
			time.sleep(0.3)
		else:
			self._window.set_input_focus(X.RevertToParent, X.CurrentTime)
			self._display.sync()
		return self

	def resize(self, width, height):
		"""Asks the window manager for a size of the content, in pixels, after taking it out of maximised"""
		if not self._has_window_manager():
			self._window.configure(width=width, height=height)
			self._display.sync()
			time.sleep(0.5)
			return
		maximized = [self._display.intern_atom(f"_NET_WM_STATE_MAXIMIZED_{axis}") for axis in ("VERT", "HORZ")]
		self._ask_window_manager("_NET_WM_STATE", [0, *maximized, 2, 0])
		# Width and height only, from a pager: the window manager honours it like a user's resize
		self._ask_window_manager("_NET_MOVERESIZE_WINDOW", [(1 << 10) | (1 << 11) | (2 << 12), 0, 0, width, height])
		time.sleep(0.5)

	def close(self):
		"""Same as the title bar's close button"""
		if not self._has_window_manager():
			protocols, delete = (self._display.intern_atom(name) for name in ("WM_PROTOCOLS", "WM_DELETE_WINDOW"))
			self._window.send_event(protocol.event.ClientMessage(
				window=self._window, client_type=protocols, data=(32, [delete, X.CurrentTime, 0, 0, 0])))
			self._display.sync()
			return
		self._ask_window_manager("_NET_CLOSE_WINDOW", [X.CurrentTime, 2, 0, 0, 0])

	def _send(self, event_type, detail=0, **position):
		xtest.fake_input(self._display, event_type, detail, **position)
		self._display.sync()
		time.sleep(INPUT_HOLD_S)

	def move(self, x, y):
		window_x, window_y, width, height = self.geometry()
		if not (0 <= x < width and 0 <= y < height):
			sys.exit(f"{x},{y} is outside the {width}x{height} window")
		self._send(X.MotionNotify, x=window_x + x, y=window_y + y)

	def press(self, button):
		self._send(X.ButtonPress, button)

	def release(self, button):
		self._send(X.ButtonRelease, button)

	def click(self, button, count=1):
		for _ in range(count):
			self.press(button)
			self.release(button)

	def drag(self, x1, y1, x2, y2, button, steps=10):
		self.move(x1, y1)
		self.press(button)
		# In steps, so ImGui sees a drag rather than a jump
		for step in range(1, steps + 1):
			self.move(x1 + (x2 - x1) * step // steps, y1 + (y2 - y1) * step // steps)
		self.release(button)

	def key(self, name):
		"""`name` is an X keysym name, or keysyms joined with +, as in shift+a"""
		codes = []
		for part in name.split("+"):
			keysym = XK.string_to_keysym({"shift": "Shift_L", "ctrl": "Control_L", "alt": "Alt_L"}.get(part, part))
			if keysym == 0:
				sys.exit(f"unknown key {part}; use X keysym names (Return, Escape, Left, a, 5, period)")
			codes.append(self._display.keysym_to_keycode(keysym))
		for code in codes:
			self._send(X.KeyPress, code)
		for code in reversed(codes):
			self._send(X.KeyRelease, code)


def owned_pid():
	"""The PID `start` launched, if it still runs"""
	try:
		pid = int(PID_FILE.read_text())
		# The PID may have been reused by some other program since. After a rebuild, the kernel adds " (deleted)" to
		# the path of the old binary.
		return pid if Path(os.readlink(f"/proc/{pid}/exe").removesuffix(" (deleted)")) == BINARY else None
	except (OSError, ValueError):
		return None


def find_window():
	return Window(used_display()[0]).require()


def target():
	return find_window().activate()


def cmd_start(args):
	if not BINARY.exists():
		sys.exit(f"{BINARY} doesn't exist; build it first")
	# pgrep -x matches the kernel's process name, which is cut to 15 characters
	running = subprocess.run(["pgrep", "-x", BINARY.name[:15]], capture_output=True, text=True).stdout.split()
	if running:
		sys.exit(f"{BINARY.name} already runs (PID {', '.join(running)}). If gui.py started it, run `gui.py stop`; "
			"otherwise it is the user's: ask them to close it")
	CONFIG_DIR.mkdir(parents=True, exist_ok=True)
	HOME_DIR.mkdir(parents=True, exist_ok=True)
	leave_display() # that of an app that has crashed
	environment = {"SDL_AUDIO_DRIVER": "dummy", **os.environ, "XDG_CONFIG_HOME": str(CONFIG_DIR), "HOME": str(HOME_DIR)}
	name, server = USER_DISPLAY, None
	if not args.native:
		name, server = start_nested_display(WORK_DIR / "xephyr.log", f"{TITLE} test")
		# SDL would otherwise ask the desktop, which opens the file dialog on the user's screen
		environment = {"SDL_FILE_DIALOG_DRIVER": "zenity", **environment, "SDL_VIDEO_DRIVER": "x11"}
	DISPLAY_FILE.write_text(json.dumps({"name": name, "server": server}))
	with open(LOG_FILE, "w") as log:
		process = subprocess.Popen([str(BINARY), *args.extra], cwd=ROOT, stdout=log, stderr=subprocess.STDOUT,
			env={**environment, "DISPLAY": name}, start_new_session=True)
	PID_FILE.write_text(str(process.pid))
	window = Window(name)
	deadline = time.time() + 15
	while time.time() < deadline:
		if process.poll() is not None:
			leave_display()
			sys.exit(f"{BINARY.name} exited with {process.returncode}; see {LOG_FILE}")
		if window.find():
			# Give the first frames time to render
			time.sleep(1.0)
			print(f"pid {process.pid}, window {window.geometry()}, log {LOG_FILE}")
			return
		time.sleep(0.2)
	sys.exit(f"no window titled {TITLE} after 15 s; see {LOG_FILE}")


def cmd_stop(args):
	pid = owned_pid()
	if pid is None:
		leave_display()
		sys.exit("no app started by gui.py runs; a running one is the user's, leave it")
	window = Window(used_display()[0])
	if window.find():
		window.close()
	for _ in range(50):
		if owned_pid() is None:
			PID_FILE.unlink(missing_ok=True)
			leave_display()
			print(f"{pid} exited")
			return
		time.sleep(0.1)
	if not args.force:
		sys.exit(f"{pid} still runs after closing its window; rerun with --force to send SIGTERM")
	os.kill(pid, signal.SIGTERM)
	print(f"sent SIGTERM to {pid}")


def cmd_geometry(args):
	print(*find_window().geometry())


def cmd_resize(args):
	window = target()
	window.resize(args.width, args.height)
	print(*window.geometry())


def cmd_shot(args):
	if args.crop and len(args.crop) != 4:
		sys.exit("crop takes x y w h")
	x, y, width, height = target().geometry()
	if args.crop:
		x, y, width, height = x + args.crop[0], y + args.crop[1], args.crop[2], args.crop[3]
	# Only the window's own area: the rest of the screen can show the user's private windows
	ImageGrab.grab(bbox=(x, y, x + width, y + height), xdisplay=used_display()[0]).save(args.path)
	print(f"{args.path} {width}x{height}")


def cmd_diff(args):
	before, after = (Image.open(path).convert("RGB") for path in (args.before, args.after))
	if before.size != after.size:
		sys.exit(f"sizes differ: {before.size} and {after.size}")
	box = ImageChops.difference(before, after).getbbox()
	print(f"changed within x y w h: {box[0]} {box[1]} {box[2] - box[0]} {box[3] - box[1]}" if box else "identical")


def cmd_move(args):
	target().move(args.x, args.y)


def cmd_click(args):
	window = target()
	window.move(args.x, args.y)
	window.click(BUTTONS[args.button], 2 if args.double else 1)


def cmd_wheel(args):
	window = target()
	window.move(args.x, args.y)
	window.click(WHEEL_UP if args.notches > 0 else WHEEL_DOWN, abs(args.notches))


def cmd_drag(args):
	target().drag(args.x1, args.y1, args.x2, args.y2, BUTTONS[args.button])


def cmd_press(args):
	window = target()
	window.move(args.x, args.y)
	window.press(BUTTONS[args.button])


def cmd_release(args):
	find_window().release(BUTTONS[args.button])


def cmd_key(args):
	window = target()
	for name in args.names:
		window.key(name)


def cmd_wait(args):
	time.sleep(args.seconds)


def main():
	parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
	commands = parser.add_subparsers(required=True)

	def add(name, run, help_text, coordinates=(), button=False, uses_screen=True):
		command = commands.add_parser(name, help=help_text)
		for coordinate in coordinates:
			command.add_argument(coordinate, type=int)
		if button:
			command.add_argument("--button", choices=BUTTONS, default="left")
		command.set_defaults(run=run, uses_screen=uses_screen)
		return command

	start = add("start", cmd_start, "launch the app and wait for its window")
	start.add_argument("--native", action="store_true", help="on the user's screen, with their pointer")
	start.add_argument("extra", nargs="*", help="the app's own arguments, after --")
	add("stop", cmd_stop, "close what start launched", uses_screen=False).add_argument(
		"--force", action="store_true", help="SIGTERM it if closing the window doesn't end it")
	add("geometry", cmd_geometry, "print the window's x y width height", uses_screen=False)
	add("resize", cmd_resize, "ask for a window size in pixels, and print the size it got", ("width", "height"))
	shot = add("shot", cmd_shot, "screenshot the window, or a crop of it")
	shot.add_argument("path")
	shot.add_argument("crop", nargs="*", type=int, metavar="x y w h")
	diff = add("diff", cmd_diff, "print the area in which two shots differ", uses_screen=False)
	diff.add_argument("before")
	diff.add_argument("after")
	add("move", cmd_move, "leave the pointer at x y, for a hover look", ("x", "y"))
	add("click", cmd_click, "click at x y", ("x", "y"), button=True).add_argument("--double", action="store_true")
	add("wheel", cmd_wheel, "turn the wheel at x y; notches > 0 is up", ("x", "y", "notches"))
	add("drag", cmd_drag, "drag from x1 y1 to x2 y2", ("x1", "y1", "x2", "y2"), button=True)
	add("press", cmd_press, "press at x y and keep holding, for a held look", ("x", "y"), button=True)
	add("release", cmd_release, "release what press holds", button=True)
	add("key", cmd_key, "press keys, by X keysym name").add_argument("names", nargs="+")
	add("wait", cmd_wait, "wait between steps", uses_screen=False).add_argument("seconds", type=float)
	args = parser.parse_args()
	is_native = args.native if args.run is cmd_start else used_display()[1] is None
	if args.uses_screen and is_native and is_screen_locked():
		sys.exit("the screen is locked; wait until the user unlocks it")
	args.run(args)


if __name__ == "__main__":
	main()
