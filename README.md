# ImSDR

A software-defined radio receiver for Linux, written in C++23 with [Dear ImGui](https://github.com/ocornut/imgui), Vulkan and [SDL3](https://github.com/libsdl-org/SDL).

ImSDR is at an early stage: it plays baseband recordings in the SigMF format and shows their spectrum and waterfall. It also receives with the HackRF, and has all its settings. A radio receives WFM in stereo with the station name and radio text from RDS, NFM, AM, USB, LSB and CW, with squelch, tone squelch (CTCSS), automatic gain, a noise blanker, an automatic notch, noise reduction and a peak filter for CW. Its band can be dragged across the spectrum, and its edges set there.

## Requirements

- Linux with X11 or Wayland
- A GPU and driver with Vulkan 1.3
- GCC 13 or newer
- CMake 3.28 or newer

On Ubuntu 24.04 or Linux Mint 22, this installs everything needed to build:

```sh
sudo apt install \
    build-essential cmake git pkg-config \
    libvulkan-dev glslc \
    libdbus-1-dev libhackrf-dev \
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
| `libx11-dev` to `libxtst-dev` | SDL3 on X11 |
| `libwayland-dev`, `libxkbcommon-dev`, `libegl-dev`, `libdecor-0-dev` | SDL3 on Wayland |
| `libpipewire-0.3-dev`, `libpulse-dev`, `libasound2-dev` | SDL3 audio output |

SDL3, Dear ImGui and [Glaze](https://github.com/stephenberry/glaze) (JSON) are git submodules, built together with the app. They don't have to be installed.

For development, these are useful too:

```sh
sudo apt install gdb vulkan-validationlayers mesa-vulkan-drivers python3-venv desktop-file-utils
```

## Build

```sh
git clone --recurse-submodules https://github.com/lukas-hosek/ImSDR.git
cd ImSDR
cmake -S . -B build
cmake --build build -j$(nproc)
```

If you cloned without the submodules, fetch them with `git submodule update --init`.

## Run

```sh
./build/imsdr
```

The source list in the top bar opens a recording, and so does its path as an argument: `./build/imsdr recording.sigmf-meta`.

`--vulkan-validation` checks every Vulkan call and reports mistakes in the terminal. It needs `vulkan-validationlayers`.

## Install

```sh
sudo cmake --install build
```

This puts `imsdr` in `/usr/local/bin`, with an entry in the application menu and its icon. `--prefix` chooses another place, such as `~/.local`.

## Development

- `.vscode/` has the build, run and debug tasks for VS Code
- [docs/architecture.md](docs/architecture.md) describes the planned design
- The tests need Python with a few packages, `vulkan-validationlayers`, `mesa-vulkan-drivers` for a Vulkan driver that runs on the CPU, and `desktop-file-utils` to check the launcher entry. Set Python up before configuring the build:

  ```sh
  python3 -m venv .venv
  .venv/bin/pip install -r requirements.txt
  ```

  `cmake --workflow --preset default` then builds everything and runs all tests. The presets `thread` and `address` do the same with ThreadSanitizer, and with AddressSanitizer and UndefinedBehaviorSanitizer
- `.venv/bin/python -m tests.signals.band <path>` writes a SigMF recording of a band with one signal of every kind, to try things out without an antenna
- The GUI tests drive the app in an X11 session: [.claude/skills/gui-test/SKILL.md](.claude/skills/gui-test/SKILL.md) explains how to use them

## Licence

ImSDR is released under the [MIT licence](LICENSE). The libraries in `src/third-party/` have their own licences, included in their folders.
