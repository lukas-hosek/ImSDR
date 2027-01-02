# ImSDR

A software-defined radio receiver for Linux, written in C++23 with [Dear ImGui](https://github.com/ocornut/imgui), Vulkan and [SDL3](https://github.com/libsdl-org/SDL).

![ImSDR receives the FM band with a HackRF: two WFM radios, one showing the station name and song from RDS, over the spectrum and waterfall](docs/screenshot.png)

## Features

- **Sources:** the HackRF, the Airspy R2 and RTL-SDR sticks with all their settings, also through an up- or down-converter. Or baseband recordings, in the [SigMF](https://sigmf.org) format or raw as [SatDump](https://github.com/SatDump/SatDump) writes them, with a bar to scrub through them
- **Spectrum and waterfall**, calculated and drawn by the GPU
- **Radios:** WFM in stereo with the station name and radio text from RDS, NFM, AM, USB, LSB and CW. They have a squelch, tone squelch (CTCSS), automatic gain, a noise blanker, an automatic notch, noise reduction and a peak filter for CW. Several can receive at once, anywhere in the span
- **Metop's weather satellites:** a decoder for their AHRPT signal at 1701.3 MHz. It writes the frames that it received to a CADU file, from which SatDump and other programs make pictures. It shows the signal's strength, constellation and bit errors, which helps with pointing the antenna
- **Recording:** the audio of each radio as WAV, if you like only while its squelch is open. And the baseband as SigMF: the whole span, or a slice cut out of it
- **Bookmarks** for frequencies with everything set for them, and for places in a recording
- It tells you when samples were lost, and where. At the next start, everything is as you left it

## Requirements

- Linux with X11 or Wayland
- A processor with AVX2 and FMA: most from Intel since Haswell (2013), all from AMD since Zen (2017)
- A GPU and driver with Vulkan 1.3
- GCC 13 or newer
- CMake 3.28 or newer

On Ubuntu 24.04 or Linux Mint 22, this installs everything needed to build:

```sh
sudo apt install \
    build-essential cmake git pkg-config \
    libvulkan-dev glslc \
    libdbus-1-dev libhackrf-dev libairspy-dev librtlsdr-dev \
    libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxfixes-dev libxss-dev libxtst-dev \
    libwayland-dev libxkbcommon-dev libegl-dev libdecor-0-dev \
    libpipewire-0.3-dev libpulse-dev libasound2-dev
```

| Packages | Used for |
|---|---|
| `build-essential`, `cmake`, `git`, `pkg-config` | Compiler and build tools |
| `libvulkan-dev`, `glslc` | Drawing and signal processing on the GPU |
| `libdbus-1-dev` | File dialogs, and raised priorities for the threads that process samples |
| `libhackrf-dev` | Receiving with the HackRF |
| `libairspy-dev` | Receiving with the Airspy R2 |
| `librtlsdr-dev` | Receiving with an RTL-SDR |
| `libx11-dev` to `libxtst-dev` | SDL3 on X11 |
| `libwayland-dev`, `libxkbcommon-dev`, `libegl-dev`, `libdecor-0-dev` | SDL3 on Wayland |
| `libpipewire-0.3-dev`, `libpulse-dev`, `libasound2-dev` | SDL3 audio output |

SDL3, Dear ImGui and [Glaze](https://github.com/stephenberry/glaze) (JSON) are git submodules, built together with the app. They don't have to be installed.

For development, these are useful too:

```sh
sudo apt install gdb vulkan-validationlayers mesa-vulkan-drivers python3-venv desktop-file-utils \
    xserver-xephyr xinput
```

## Build

```sh
git clone --recurse-submodules https://github.com/lukas-hosek/ImSDR.git
cd ImSDR
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --target imsdr -j$(nproc)
```

This builds only the app. Without `--target imsdr`, the tests are built too.

If you cloned without the submodules, fetch them with `git submodule update --init`.

## Run

```sh
./build/imsdr
```

1. Pick a source in the list in the top bar: the HackRF, the Airspy R2, an RTL-SDR, or "Baseband player…" to open a recording. The path of a recording as an argument works too: `./build/imsdr recording.sigmf-meta`
2. Press the Play key on the left of it
3. Tune with the two dials in the top bar. The left one is the centre of what the SDR receives, the right one is the radio's frequency. Turn the mouse wheel over a digit, or click to type a frequency
4. Choose the radio's mode, such as WFM or USB, in its window on the left. The cog beside its name has more settings

In the spectrum and the waterfall:

- The wheel zooms. Once zoomed in, a drag with the middle button or the scroll bar under the frequencies shows another part
- A click tunes the selected radio to that frequency
- A drag with the right button tunes the SDR. While the padlock in the top bar is closed, the radios move along with it
- Drag a radio by the tag at its top, and the edges of its band by their grips
- Drag the levels at the top and bottom of the scale to change the range of colours
- Click a bookmark's tag to go there

Recordings of radios and of the Metop decoder go to `~/ImSDR/Recordings` and baseband recordings to `~/ImSDR/Baseband`, unless you pick another folder. The folder and the name can have macros such as `{year}`, `{month}` and `{freq}`, which their tooltips explain: `~/ImSDR/Recordings/{year}-{month}` makes a folder for each month. While the baseband or Metop is recorded, the tuning and the sample rate of the SDR are locked.

If your SDR isn't found although it is plugged in, your user may not be allowed to use it: `sudo usermod -aG plugdev $USER`, then log in again.

`--vulkan-validation` checks every Vulkan call and reports mistakes in the terminal. It needs `vulkan-validationlayers`.

## Install

```sh
sudo cmake --install build
```

This puts `imsdr` in `/usr/local/bin`, with an entry in the application menu and its icon. `--prefix` chooses another place, such as `~/.local`.

## Development

- `.vscode/` has the build, run and debug tasks for VS Code
- [docs/features.md](docs/features.md) lists what is implemented and what is planned
- [docs/architecture.md](docs/architecture.md) describes the design, and [docs/interfaces.md](docs/interfaces.md) how a new source or demodulator fits in
- The tests need Python with a few packages, `vulkan-validationlayers`, `mesa-vulkan-drivers` for a Vulkan driver that runs on the CPU, and `desktop-file-utils` to check the launcher entry. Set Python up before configuring the build:

  ```sh
  python3 -m venv .venv
  .venv/bin/pip install -r requirements.txt
  ```

  `cmake --workflow --preset default` then builds everything and runs all tests, and `cmake --workflow --preset app` builds only the app. The presets `thread` and `address` do the same with ThreadSanitizer, and with AddressSanitizer and UndefinedBehaviorSanitizer
- `.venv/bin/python -m tests.long_run --hours 8` uses the app at random for hours: it starts, stops and switches the sources, tunes, adds and removes radios, records and plays the recordings back. It checks that nothing crashes, no samples are lost, the recordings are complete and the memory doesn't grow. It needs a HackRF, and runs in a nested X server with a pointer of its own (`xserver-xephyr`, `xinput`)
- `.venv/bin/python -m tests.signals.band <path>` writes a SigMF recording of a band with one signal of every kind, to try things out without an antenna
- The GUI tests drive the app in an X11 session: [.claude/skills/gui-test/SKILL.md](.claude/skills/gui-test/SKILL.md) explains how to use them

## Licence

ImSDR is released under the [MIT licence](LICENSE). The libraries in `src/third-party/` have their own licences, included in their folders.
