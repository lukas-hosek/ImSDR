#!/usr/bin/env python3
"""Launch, drive and screenshot the imgui-bevel demo on an X11 display.

It runs build/demo/imgui_bevel_demo of the checkout it sits in; GUI_TEST_BINARY overrides the path.
Coordinates are pixels relative to the demo's window, the same as in a full-resolution `shot`.
Only python-xlib and PIL: xdotool, scrot and ImageMagick may be missing. xwd isn't used either: on an
NVIDIA X server it packs pixels at 3 bytes while saying 32 bits per pixel, which garbles naive converters.
"""
import argparse
import os
import signal
import subprocess
import sys
import time
from pathlib import Path

from PIL import ImageGrab
from Xlib import X, XK, display, protocol
from Xlib.ext import xtest

DISPLAY = os.environ.get("DISPLAY", ":0")
# The library's root: this file is .claude/skills/gui-test/gui.py in it, standalone or as a subtree
ROOT = Path(__file__).resolve().parents[3]
BINARY = Path(os.environ.get("GUI_TEST_BINARY") or ROOT / "build" / "demo" / "imgui_bevel_demo").resolve()
NAME = BINARY.name
TITLE = "imgui-bevel demo"
PID_FILE = ROOT / "build" / "gui-test.pid"
LOG_FILE = ROOT / "build" / "gui-test.log"
# ImGui reads input once per frame; held this long, a press and its release land in different frames
INPUT_HOLD_S = 0.05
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


def connect():
	return display.Display(DISPLAY)


def find_window(d):
	"""The top-level window titled exactly TITLE. Other windows (an editor with the project open) only contain it."""
	root = d.screen().root
	clients = root.get_full_property(d.intern_atom("_NET_CLIENT_LIST"), X.AnyPropertyType)
	net_wm_name = d.intern_atom("_NET_WM_NAME")
	for wid in clients.value if clients else []:
		window = d.create_resource_object("window", wid)
		name = window.get_full_property(net_wm_name, 0)
		title = name.value.decode("utf-8", "replace") if name else window.get_wm_name()
		if title == TITLE:
			return window
	return None


def require_window(d):
	window = find_window(d)
	if window is None:
		sys.exit(f"no {TITLE} window; run `gui.py start` first")
	return window


def geometry(d, window):
	"""x, y of the window's content on the root window, then its width and height"""
	g = window.get_geometry()
	origin = window.translate_coords(d.screen().root, 0, 0)
	return -origin.x, -origin.y, g.width, g.height


def activate(d, window):
	"""Raise and focus it, so a screenshot shows it and not what overlaps it, and keys go to it"""
	root = d.screen().root
	event = protocol.event.ClientMessage(
		window=window, client_type=d.intern_atom("_NET_ACTIVE_WINDOW"), data=(32, [2, X.CurrentTime, 0, 0, 0]))
	root.send_event(event, event_mask=X.SubstructureRedirectMask | X.SubstructureNotifyMask)
	d.sync()
	time.sleep(0.3)


def owned_pid():
	"""The PID `start` launched, if it still runs"""
	try:
		pid = int(PID_FILE.read_text())
		os.kill(pid, 0)
		return pid
	except (OSError, ValueError):
		return None


def cmd_start(args):
	if not BINARY.exists():
		sys.exit(f"{BINARY} doesn't exist; build the demo first")
	# pgrep -x matches the kernel's process name, which is cut to 15 characters
	running = subprocess.run(["pgrep", "-x", NAME[:15]], capture_output=True, text=True).stdout.split()
	if running:
		# Most likely one the user opened; closing it is their call
		sys.exit(f"{NAME} already runs (PID {', '.join(running)}); ask the user to close it")
	PID_FILE.parent.mkdir(exist_ok=True)
	log = open(LOG_FILE, "w")
	process = subprocess.Popen([str(BINARY), *args.extra], cwd=ROOT, stdout=log, stderr=subprocess.STDOUT,
		env={**os.environ, "DISPLAY": DISPLAY}, start_new_session=True)
	PID_FILE.write_text(str(process.pid))
	d = connect()
	deadline = time.time() + 15
	while time.time() < deadline:
		if process.poll() is not None:
			sys.exit(f"{NAME} exited with {process.returncode}; see {LOG_FILE}")
		window = find_window(d)
		if window is not None:
			# Give the first frames time to render
			time.sleep(1.0)
			print(f"pid {process.pid}, window {geometry(d, window)}, log {LOG_FILE}")
			return
		time.sleep(0.2)
	sys.exit(f"no window after 15 s; see {LOG_FILE}")


def cmd_geometry(args):
	d = connect()
	print(*geometry(d, require_window(d)))


def cmd_shot(args):
	d = connect()
	window = require_window(d)
	activate(d, window)
	x, y, w, h = geometry(d, window)
	if args.crop:
		cx, cy, cw, ch = args.crop
		x, y, w, h = x + cx, y + cy, cw, ch
	# Only the window's own area: the rest of the screen can show the user's private windows
	ImageGrab.grab(bbox=(x, y, x + w, y + h), xdisplay=DISPLAY).save(args.path)
	print(f"{args.path} {w}x{h}")


def cmd_key(args):
	d = connect()
	activate(d, require_window(d))
	for name in args.names:
		keysym = XK.string_to_keysym(name)
		if keysym == 0:
			sys.exit(f"unknown key {name}; use X keysym names (q, Tab, Escape, Left)")
		keycode = d.keysym_to_keycode(keysym)
		xtest.fake_input(d, X.KeyPress, keycode)
		d.sync()
		time.sleep(INPUT_HOLD_S)
		xtest.fake_input(d, X.KeyRelease, keycode)
		d.sync()
		time.sleep(INPUT_HOLD_S)


def move_to(d, window, x, y):
	wx, wy, _, _ = geometry(d, window)
	xtest.fake_input(d, X.MotionNotify, x=wx + x, y=wy + y)
	d.sync()
	time.sleep(INPUT_HOLD_S)


def cmd_move(args):
	"""Leaves the pointer over a control, so the next shot shows its hover look"""
	d = connect()
	window = require_window(d)
	activate(d, window)
	move_to(d, window, args.x, args.y)


def cmd_click(args):
	d = connect()
	window = require_window(d)
	activate(d, window)
	move_to(d, window, args.x, args.y)
	xtest.fake_input(d, X.ButtonPress, 1)
	d.sync()
	time.sleep(INPUT_HOLD_S)
	xtest.fake_input(d, X.ButtonRelease, 1)
	d.sync()
	time.sleep(INPUT_HOLD_S)


def cmd_drag(args):
	d = connect()
	window = require_window(d)
	activate(d, window)
	move_to(d, window, args.x1, args.y1)
	xtest.fake_input(d, X.ButtonPress, 1)
	d.sync()
	time.sleep(INPUT_HOLD_S)
	# In steps, so ImGui sees the drag rather than a jump
	for step in range(1, 11):
		move_to(d, window, args.x1 + (args.x2 - args.x1) * step // 10, args.y1 + (args.y2 - args.y1) * step // 10)
	xtest.fake_input(d, X.ButtonRelease, 1)
	d.sync()
	time.sleep(INPUT_HOLD_S)


def cmd_wait(args):
	"""Lets an animation run between steps"""
	time.sleep(args.seconds)


def cmd_stop(args):
	pid = owned_pid()
	if pid is None:
		sys.exit(f"no {NAME} started by gui.py runs; a running one is the user's, leave it")
	d = connect()
	window = find_window(d)
	if window is not None:
		# Escape quits, or closes the popup if one is open; then q quits. q is sent only to a window still open,
		# so it never lands in another app
		cmd_key(argparse.Namespace(names=["Escape"]))
		time.sleep(0.3)
		if find_window(d) is not None:
			cmd_key(argparse.Namespace(names=["q"]))
	for _ in range(50):
		try:
			os.kill(pid, 0)
		except OSError:
			PID_FILE.unlink(missing_ok=True)
			print(f"{NAME} {pid} exited")
			return
		time.sleep(0.1)
	if args.force:
		os.kill(pid, signal.SIGTERM)
		print(f"sent SIGTERM to {pid}")
	else:
		sys.exit(f"{NAME} {pid} still runs after q; rerun with --force to send SIGTERM")


def main():
	parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
	sub = parser.add_subparsers(required=True)
	p = sub.add_parser("start", help="launch the demo and wait for its window")
	p.add_argument("extra", nargs="*", help="the demo's arguments, after --: -- --theme crimson")
	p.set_defaults(run=cmd_start)
	sub.add_parser("geometry", help="print the window's x y width height").set_defaults(run=cmd_geometry)
	p = sub.add_parser("shot", help="screenshot the window, or a window-relative crop of it")
	p.add_argument("path")
	p.add_argument("crop", nargs="*", type=int, metavar="x y w h")
	p.set_defaults(run=cmd_shot)
	p = sub.add_parser("key", help="press keys, by X keysym name")
	p.add_argument("names", nargs="+")
	p.set_defaults(run=cmd_key)
	p = sub.add_parser("move", help="move the pointer to window-relative x y without clicking")
	p.add_argument("x", type=int)
	p.add_argument("y", type=int)
	p.set_defaults(run=cmd_move)
	p = sub.add_parser("click", help="left-click at window-relative x y")
	p.add_argument("x", type=int)
	p.add_argument("y", type=int)
	p.set_defaults(run=cmd_click)
	p = sub.add_parser("drag", help="left-drag from x1 y1 to x2 y2")
	for name in ("x1", "y1", "x2", "y2"):
		p.add_argument(name, type=int)
	p.set_defaults(run=cmd_drag)
	p = sub.add_parser("wait", help="wait while the wave animates")
	p.add_argument("seconds", type=float)
	p.set_defaults(run=cmd_wait)
	p = sub.add_parser("stop", help="quit what start launched")
	p.add_argument("--force", action="store_true", help="SIGTERM it if q doesn't close it")
	p.set_defaults(run=cmd_stop)
	args = parser.parse_args()
	if getattr(args, "crop", None) and len(args.crop) != 4:
		parser.error("crop takes x y w h")
	if args.run not in (cmd_wait, cmd_geometry) and is_screen_locked():
		sys.exit("the screen is locked; wait until the user unlocks it")
	args.run(args)


if __name__ == "__main__":
	main()
