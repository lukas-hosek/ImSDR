#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# ImSDR - copyright (c) 2026 Lukas Hosek
"""Runs Xephyr in a window that is minimized as soon as it appears and never takes the focus from the user.

	nested_display.py TITLE WIDTH HEIGHT

Xephyr can't do this by itself, but it can show its screen in a window of somebody else. Prints the PID of Xephyr, then
the number of its display. Ends together with Xephyr, and ends it when the user closes the window.
"""
import select
import subprocess
import sys

from Xlib import X, Xutil, display, protocol


def create_window(connection, title, width, height):
	screen = connection.screen()
	window = screen.root.create_window(0, 0, width, height, 0, screen.root_depth,
		background_pixel=screen.black_pixel, event_mask=X.StructureNotifyMask)
	window.set_wm_name(title)
	window.set_wm_protocols([connection.intern_atom("WM_DELETE_WINDOW")])
	# Without input it gets no focus. A _NET_WM_USER_TIME of 0 would do that too, but then the window manager says in
	# the panel that the window wants attention.
	window.set_wm_hints(flags=Xutil.InputHint | Xutil.StateHint, input=0, initial_state=Xutil.IconicState)
	# Xephyr's screen keeps the size that the window has when it starts
	window.set_wm_normal_hints(flags=Xutil.PMinSize | Xutil.PMaxSize, min_width=width, min_height=height,
		max_width=width, max_height=height)
	return window


def minimize(connection, window):
	"""Not every window manager heeds the initial state, such as Cinnamon's"""
	event = protocol.event.ClientMessage(window=window, client_type=connection.intern_atom("WM_CHANGE_STATE"),
		data=(32, [Xutil.IconicState, 0, 0, 0, 0]))
	connection.screen().root.send_event(event, event_mask=X.SubstructureRedirectMask | X.SubstructureNotifyMask)


def main(title, width, height):
	connection = display.Display()
	window = create_window(connection, title, width, height)
	window.map()
	connection.flush()
	# Without -noreset, it would enable its input devices again whenever its last client disconnects
	server = subprocess.Popen(["Xephyr", "-displayfd", "1", "-parent", str(window.id), "-no-host-grab", "-noreset"])
	print(server.pid, flush=True)
	is_new = True
	while server.poll() is None:
		select.select([connection], [], [], 0.2)
		while connection.pending_events() > 0:
			event = connection.next_event()
			# Only once: later, it is the user who looks at it
			if event.type == X.MapNotify and event.window == window and is_new:
				minimize(connection, window)
				is_new = False
			elif event.type == X.ClientMessage: # the only one that it asks for is to close
				server.terminate()
		connection.flush()


if __name__ == "__main__":
	main(sys.argv[1], int(sys.argv[2]), int(sys.argv[3]))
