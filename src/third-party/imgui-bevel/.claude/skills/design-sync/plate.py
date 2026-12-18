#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
# imgui-bevel - copyright (c) 2026 Lukas Hosek
"""Render the pages of a design without the network, and measure the text on them.

`render` takes a folder with the pages, such as the plates of a design canvas (see SKILL.md), and writes two files for
each: <Name>.png, at 1x scale, and <Name>.txt with the place and the font of every text. `side` puts the same part of a
page and of a screenshot of the app next to each other; it needs Pillow.
"""
import argparse
import functools
import html
import http.server
import re
import shutil
import subprocess
import sys
import tempfile
import threading
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
# The same files that LoadDefaultFonts() has compiled in
FONT_DIR = ROOT / "fonts" / "JetBrainsMono"
FONT_FACES = "".join(
	f"@font-face{{font-family:'JetBrains Mono';font-weight:{weight};font-style:{style};src:url(/fonts/{name}.ttf)}}\n"
	for weight, style, name in (
		(400, "normal", "JetBrainsMono-Regular"),
		(600, "normal", "JetBrainsMono-SemiBold"),
		(400, "italic", "JetBrainsMono-Italic"),
	)
)
BROWSERS = ("chromium", "chromium-browser", "google-chrome")
# A script may draw the page, so the text is measured a while after it has loaded
MEASURING_SCRIPT = """<script>setTimeout(() => {
	const lines = [];
	const walker = document.createTreeWalker(document.body, NodeFilter.SHOW_TEXT);
	for (let node; (node = walker.nextNode());) {
		const text = node.textContent.trim();
		const element = node.parentElement;
		if (!text || ['SCRIPT', 'STYLE'].includes(element.tagName)) continue;
		const range = document.createRange();
		range.selectNodeContents(node);
		const rect = range.getBoundingClientRect();
		if (!rect.width) continue;
		const style = getComputedStyle(element);
		const numbers = [rect.left, rect.right, (rect.top + rect.bottom) / 2].map(value => value.toFixed(1).padStart(7));
		lines.push([...numbers, style.fontSize, style.fontWeight, style.fontStyle, text.slice(0, 60)].join('  '));
	}
	const output = document.createElement('pre');
	output.id = 'measured-text';
	output.textContent = lines.join('\\n');
	document.body.appendChild(output);
}, 2500)</script>"""
TABLE_HEADING = "   left    right   middle  font: size, weight, style, then the text\n"


class PageHandler(http.server.SimpleHTTPRequestHandler):
	"""Serves the folder, with the library's fonts in each page and the measuring script on request."""

	def log_message(self, *arguments):
		pass

	def do_GET(self):
		path, _, query = self.path.partition("?")
		root = Path(self.directory).resolve()
		file = FONT_DIR / Path(path).name if path.startswith("/fonts/") else (root / path.lstrip("/")).resolve()
		if not file.is_file() or not (file.is_relative_to(root) or file.parent == FONT_DIR):
			self.send_error(404)
			return
		content = file.read_bytes()
		content_type = self.guess_type(str(file))
		if path.startswith("/_blob/"):
			content_type = "text/css"  # a canvas's stylesheets have no extension that would tell
		elif file.suffix == ".html":
			content = content.replace(b"<head>", f"<head><style>{FONT_FACES}</style>".encode(), 1)
			if query == "measure":
				content = content.replace(b"</body>", MEASURING_SCRIPT.encode() + b"</body>")
		self.send_response(200)
		self.send_header("Content-Type", content_type)
		self.send_header("Content-Length", str(len(content)))
		self.end_headers()
		self.wfile.write(content)


def run_browser(address, size, profile, *arguments):
	"""Opens the page in a browser that reaches nothing but this server, and returns its output."""
	browser = next(filter(None, map(shutil.which, BROWSERS)), None)
	if not browser:
		sys.exit(f"None of these browsers is installed: {', '.join(BROWSERS)}")
	return subprocess.run(
		[browser, "--headless=new", "--disable-gpu", "--hide-scrollbars", f"--user-data-dir={profile}",
			"--host-resolver-rules=MAP * ~NOTFOUND, EXCLUDE 127.0.0.1", f"--window-size={size}",
			"--virtual-time-budget=6000", *arguments, address],
		check=True, timeout=90, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True).stdout


def render(options):
	options.out.mkdir(parents=True, exist_ok=True)
	server = http.server.ThreadingHTTPServer(
		("127.0.0.1", 0), functools.partial(PageHandler, directory=str(options.folder)))
	threading.Thread(target=server.serve_forever, daemon=True).start()
	with tempfile.TemporaryDirectory() as profile:
		for name in options.pages:
			file = next((f"{name}{end}" for end in (".dc.html", ".html") if (options.folder / f"{name}{end}").is_file()), None)
			if not file:
				sys.exit(f"{options.folder} has no {name}.dc.html or {name}.html")
			address = f"http://127.0.0.1:{server.server_port}/{file}"
			picture = options.out / f"{name}.png"
			run_browser(address, options.size, profile, f"--screenshot={picture.resolve()}")
			page = run_browser(f"{address}?measure", options.size, profile, "--dump-dom")
			measured = re.search(r'<pre id="measured-text">(.*?)</pre>', page, re.DOTALL)
			if not measured or not measured[1]:
				sys.exit(f"{name} shows no text. Is a file missing that it needs? See SKILL.md")
			table = options.out / f"{name}.txt"
			table.write_text(TABLE_HEADING + html.unescape(measured[1]) + "\n", encoding="utf-8")
			print(picture, table, sep="\n")
	server.shutdown()


def side(options):
	from PIL import Image  # the only command that needs it

	left, top, width, height = options.area
	app_left, app_top = options.app_at or (left, top)
	gap = 8
	picture = Image.new("RGB", (2 * width + gap, height), "red")
	parts = ((options.page, left, top, 0), (options.app, app_left, app_top, width + gap))
	for file, x, y, target in parts:
		with Image.open(file) as image:
			picture.paste(image.convert("RGB").crop((x, y, x + width, y + height)), (target, 0))
	picture.save(options.out)
	print(options.out)


def main():
	parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
	commands = parser.add_subparsers(required=True)
	command = commands.add_parser("render", help="render pages and measure their text")
	command.add_argument("folder", type=Path, help="with the files of the design")
	command.add_argument("pages", nargs="+", help="their names, without .dc.html or .html")
	command.add_argument("--size", default="1440,900", help="of the page, as WIDTH,HEIGHT")
	command.add_argument("--out", type=Path, required=True, help="folder for the results")
	command.set_defaults(run=render)
	command = commands.add_parser("side", help="the page on the left, the app on the right")
	command.add_argument("out", type=Path)
	command.add_argument("page", type=Path)
	command.add_argument("app", type=Path)
	command.add_argument("area", nargs=4, type=int, metavar=("X", "Y", "W", "H"))
	command.add_argument("--app-at", nargs=2, type=int, metavar=("X", "Y"), help="if it is elsewhere in the app")
	command.set_defaults(run=side)
	options = parser.parse_args()
	options.run(options)


if __name__ == "__main__":
	main()
