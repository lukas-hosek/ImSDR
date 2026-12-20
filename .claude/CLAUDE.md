# ImSDR

Software-defined radio receiver for Linux, in C++23 with Dear ImGui. The binary is `imsdr`. It receives with the HackRF and the Airspy R2, or plays baseband files.

Status: the app plays SigMF recordings, with a transport bar to scrub through them and a popover that corrects their metadata, or receives with the HackRF or the Airspy R2, can be tuned, also through a converter, and shows the spectrum and waterfall, whose FFT, palette, speed and frame cap are set in the Display popover. The wheel zooms into them, and the middle button and a scroll bar move the part that is visible. The status bar tells how full the queues are and how often samples were lost, and its tooltip where. A dashed line marks the centre of the span. The sidebar has the settings of the source, and those of the radios, which are added and removed there. The HackRF and the player have a DC block and an IQ balancer against mirror images. The gain of the Airspy is one of two presets with a level, or set by hand for each stage. The sidebar folds to a rail of keys that fly the windows out. The window and the launcher entry, which `cmake --install` adds, have the app's icon. A radio receives WFM in stereo with RDS, NFM, AM, USB, LSB and CW, with squelch, tone squelch, AGC, noise blanker, automatic notch, noise reduction and the CW peak filter. Each radio's band shows on the spectrum, where it can be dragged and its edges set. A radio records its audio as WAV with the REC key in its header, also only while its squelch is open, into a folder and under a name set in its popover. The baseband recorder, at the bottom of the sidebar, records the whole span as SigMF, as received or as ci16 or cf32, or a slice of it that is tuned like a radio. While it records, the SDR is locked: its tuning, rate, filters and converter, and the slice. When the app quits, it first finishes the recordings, and shows them in a dialog if that takes a while. At the next start, everything is as it was: modules, frequencies, window and view, except the Bias-T, which is never stored. Bookmarks remember a radio, the slice or the centre frequency; they are listed in the top bar and shown as tags in the spectrum. Places in a recording have their own, in the transport bar. The user's own converters are saved as presets. Keep this file up to date as that changes.

## Design
- The design lives in the claude.ai Design canvas "ImSDR — GUI design": https://claude.ai/artifact/2fVgqepxZ9UqzaCMDPEhWG (slug `0d7914b1-a60d-4f31-b5f0-388f19991ea9`). It is the source of truth for the UI and its behaviour. **Read the relevant plate and notes before implementing a piece of UI**
- Read it with the claude-artifacts tools `list_files` and `read_file` (`read_artifact` doesn't show its content). `project/canvas.json` has the pages, plate titles and all the notes; each plate is `project/<Name>.dc.html`
- Pages that show what is implemented, with a ✓ in front of each title: "Current state" (`hybrid`: main window plates A to V, popovers, and the decisions and behaviour notes), "Popover behaviour" (`popovers`), "imgui-bevel controls" (`controls`)
- Page "Not implemented yet" (`window`): the title bar with tabs, and sources, decoders and formats for later. When one is built, its plates and notes move to the other pages
- The app has the sizes of the plates, also of the text: a font size means the same in both. Use the `design-sync` skill (`.claude/skills/design-sync`) when you implement a plate, and when you update the canvas to the app. It builds on the one of imgui-bevel, which says how CSS sizes become those in the code, and measures plates
- Most Hybrid* plates are thin variants that mount `Hybrid.dc.html`; `Spectrum.dc.html` is the shared spectrum + waterfall
- The controls are designed in the Design System "imgui-bevel": https://claude.ai/artifact/N2LaX7UvqztMoBiP9RSoWe (slug `aa3fb890-278e-4d7f-968a-ef03dbdc9d97`)
- `docs/architecture.md` has the non-UI side of the design: streams, threads, modules, DSP, recording formats. Read it before working on sources, demodulators or the recorder
- `docs/interfaces.md` has the module interfaces: sources, demodulators, the recorder, their panels, and how they exchange blocks, settings and status. Read it before adding or changing a module
- Keep both documents up to date when the design changes during implementation, in the same change as the code. They describe the current state, not the history: replace what is outdated, don't add a changelog
- Change the canvas only when the user asks. If code has to depart from the design, say so

## Stack
- C++23, GCC 13.3, CMake 3.28. GCC 13 has no `-std=c++26`
  - Available: `<expected>`, `<stacktrace>`, `std::move_only_function`, `views::zip/enumerate/chunk`, multidimensional `operator[]`, `if consteval`
  - Missing: `<print>`, `<generator>`, `<mdspan>`, `<flat_map>`, `ranges::to`, deducing `this`. Use `std::format` for text
- Vulkan for rendering and for compute (FFT, waterfall). SDL3 for the window, input and Vulkan surface. ImGui's SDL3 and Vulkan backends
- SDL3 is built from the submodule, but takes the X11, Wayland and audio headers from the system. Without any audio `-dev` package it still builds, with no usable audio device
- Glaze for JSON. Its version is pinned, because new major versions may drop GCC 13. Include it only in .cpp files, as it compiles slowly. Read with `error_on_unknown_keys = false`
- Our own SIMD code and our own compute shader FFT, not a library. Minimum CPU: AVX2 + FMA
- libhackrf and libairspy (system packages, which use the system's libusb) for the HackRF and the Airspy R2
- imgui-bevel for every UI control (see below)

## Build and run
- Build only the app: `cmake -S . -B build && cmake --build build --target imsdr -j$(nproc)`, or `cmake --workflow --preset app`. Without the target, the tests are built too, but not run. The binary is `build/imsdr`; `.vscode/` relies on both paths
- Default build type is RelWithDebInfo: DSP is too slow at -O0
- `cmake --install build` installs only the binary, the `.desktop` entry and the icon
- `src/CMakeLists.txt` defines `imsdr_add_library()`. Each folder's `CMakeLists.txt` lists its sources explicitly and the libraries it may use
- `cmake --workflow --preset default` configures, builds and runs all tests. The presets `thread` and `address` do it with sanitizers, in `build/thread-sanitizer` and `build/address-sanitizer`
- `./build/imsdr --vulkan-validation` reports Vulkan mistakes on stderr. Run it after every change to Vulkan code; it must stay silent. It includes missing barriers for images, but not for buffers, as shaders reach those by address
- `README.md` lists the system packages with one `apt install` command. Update it whenever a dependency is added or dropped

## Layout
- `src/`: all source code, see "Source structure"
- `tests/`: tests, outside `src/`
- `src/third-party/`: dependencies. Prefer a git submodule, pinned to a release tag, over a system package
  - Submodules: `imgui` (v1.93.1), `SDL` (release-3.4.22), `glaze` (v9.1.0). After a clone: `git submodule update --init`
  - imgui-bevel is the exception, a git subtree (see below)
  - libhackrf, libairspy and libusb come from the system. Don't vendor them
- `docs/`: design documents
- `data/`: what is installed beside the binary: the launcher's `.desktop` entry and the app icon as SVG

## Git
- The user normally makes the commits. Commit only when asked; leave finished work uncommitted and say what changed
- Commit messages are a single line in the past tense, such as "Added PulseAudio support". No body, and no co-author or other attribution lines
- Other git work is non-destructive. Don't rewrite history, force-push, or discard changes unless the user asks for exactly that

## Python and testing
- Use Python freely for scripts and test harnesses, in the project venv: `.venv/bin/python`. Install packages as needed without asking, and pin them in `requirements.txt`. Set up after a clone: `python3 -m venv .venv && .venv/bin/pip install -r requirements.txt`
- The `gui-test` skill (`.claude/skills/gui-test`) launches the app, drives it with the mouse and keys, and takes screenshots. Check UI changes with it, and keep its SKILL.md up to date with the app
- `.venv/bin/python -m tests.long_run` uses the app at random for hours, through its UI, with the real HackRF and in a nested X server. How it works and what it leaves behind is in `__main__.py`. Run it for at least half an hour after changes to threads, sources, recordings or the session. It finds the controls by their position: keep `tests/long_run/controls.py` up to date with the layout, and add an action to `user.py` for a new feature
- `tests/CMakeLists.txt` has one C++ test program per library in `src/`, and `panels` for all modules' panels, written with `TEST` and `CHECK` from `tests/support/Test.hpp`. `test_<library> <text>` runs only the tests whose names contain the text
- DSP routines have no scalar C++ version. Their reference is a Python/numpy implementation in `tests/`, which the tests compare with the C++ output. `imsdr_dsp_tool` runs one routine over a file for them (`tests/tools/DspTool.cpp`, fixture `run_dsp`). The references are in `tests/reference/`
- `imsdr_gpu_tool` and `run_gpu` do the same for the GPU's compute shaders. Every such test runs on the real GPU and on `llvmpipe`, with Vulkan's validation on. The preset `thread` leaves them out
- `build/tests/imsdr_hackrf_tool <seconds>` and `imsdr_airspy_tool <seconds>` receive with the real device and report every lost sample. `tests/support/FakeHackRf.hpp` and `FakeAirspy.hpp` stand in for them in the tests
- `imsdr_record_tool` records a known signal through a `RecordingWriter`, or what the player plays with the baseband recorder. `tests/test_recording.py` kills it in the middle and fills its disk, a tmpfs of 1 MB in a user namespace that needs no root, and checks that the files can still be read. It also checks the recorder's copies byte by byte, its slices against the spectrum of the original, and their metadata against the SigMF schema with the `sigmf` package. With `IMSDR_LARGE_TESTS=1` it also writes an RF64 file of 4.4 GB
- `tests/support/AllocationCounter.hpp` counts the allocations of a thread. Use it to check that a processing thread doesn't allocate while it works
- `tests/support/ImGuiTester.hpp` runs ImGui without a window, for tests that click, drag and type. It finds the controls along a line, reads the text and tells the colour at a point. imgui-bevel has no tests of its own, so its controls are tested here too
- `build/tests/imsdr_benchmark` measures how much of a CPU core each DSP routine needs. Add new routines to it
- `tests/signals/` generates SigMF files with known signals. `tests/signals/band.py` holds a band with one signal of every kind, and says what each contains
- ThreadSanitizer crashes at startup on this kernel unless address randomisation is off. CTest takes care of it; by hand, start the program with `setarch -R`
- For `gui-test` the window title must be exactly `ImSDR`, and the app must honour `XDG_CONFIG_HOME`

## Source structure
This is the agreed plan. Create a folder when its first file arrives.
```
src/
  main.cpp
  app/          startup and main loop, session save/restore
  base/         intrusive refcounting, buffer pool, lock-free queues, math and unit helpers
  dsp/          IqBlock, NCO, FIR, half-band cascade, DC block, IQ balancer, resampler, slice extraction, demodulation, stereo, RDS
  gpu/          Vulkan device, compute pipelines, spectrum FFT, waterfall history
    shaders/
  audio/        mixer, IAudioOut and its first implementation, SdlAudioOut (SDL3 audio)
  io/           SigMF reading and writing, WAV (later FLAC)
  modules/      interfaces and shared classes: IModule, IIqSource, IDemodulator, ITunable, IRecordable, module registry, processing thread
    panels/     IModulePanel, the panel registry, and rows and texts that several panels have
    sources/    sdr/ (what every SDR needs), hackrf/, airspy/, player/ (the player is a source but not an SDR)
    demods/     radio/ (later lrpt/, hrpt/, lrit/)
    recorder/
  engine/       Receiver: active source, demodulators, converter, span rules, bookmarks
  ui/           main view, top bar, sidebar, spectrum, waterfall, status bar, popovers
  platform/     SDL window, input, window chrome, OS paths and other OS-specific code
  third-party/
```
- Folders are lowercase and match their namespace: `dsp/` is `namespace dsp`
- Dependencies point one way: `base` <- `dsp` <- `audio` <- `modules` <- `engine` <- `ui` <- `app`. The helpers `gpu`, `audio`, `io` and `platform` never include anything from `modules` or above
- `base`, `dsp` and `io` never include ImGui, SDL or Vulkan, so the signal path runs and is tested without a window
- Each folder is its own CMake library target, so that a wrong include fails the build where possible
- A module owns its UI, in separate files and libraries: `HackRfSource.cpp` (`imsdr_hackrf`) talks to the hardware, `HackRfPanel.cpp` (`imsdr_hackrf_panel`) draws the settings
- Algorithms go in `dsp/`, wiring in `modules/`: the FM demodulator is in `dsp/`, the Radio module connects it to the stream, audio and settings
- `base/` gets only what is needed. Use the standard library where it does the job

## Portability
Linux comes first, but a Windows port is planned. Don't build Windows support yet; just don't make it harder.
- OS-specific code lives only in `platform/`, in `audio/` behind `IAudioOut`, and in the hardware sources. Choose the implementation by file in CMake, not with `#ifdef`s spread through the code
- No POSIX or Linux headers (`unistd.h`, `sys/*`, `pthread.h`) elsewhere. Use the standard library: `std::filesystem`, `std::jthread`, `std::chrono`
- Standard C++ only, no GNU extensions (`CMAKE_CXX_EXTENSIONS OFF`), so MSVC can compile it. Wrap GCC builtins and SIMD intrinsics in `base/`; nothing else uses them directly. AVX2 intrinsics are the same in MSVC
- `long` is 32 bits on Windows: use fixed-width types for sample counts, frequencies and file offsets
- Open files in binary mode, and pass `std::filesystem::path` rather than `std::string` paths
- Ask `platform/` for the config and recording folders; never build `~/.config` paths elsewhere

## imgui-bevel
The user's own library of bevelled ImGui controls (github.com/lukas-hosek/imgui-bevel), a git subtree in `src/third-party/imgui-bevel`. It is actively developed here, on the library's `imsdr` branch.
- Change it freely whenever ImSDR needs a new control, a fix or a new look, and commit it like any ImSDR file. Read its own `.claude/CLAUDE.md` first
- New generic controls belong in the library, not in ImSDR. The canvas's `controls` page shows those that were made for ImSDR: FrequencyDial, Splitter, ScrollBar, LevelMeter, SidePanel with its sections, Rail, ScrubBar, EditableList, and DockWindow with Form for a module's window
- Keep it free of ImSDR: no ImSDR names, includes or examples
- wifiscan also uses and develops it, on the `wifiscan` branch. The branches meet in `main`, so don't break the existing controls. Its look may change: the user brings wifiscan in line when it gets the change
- Publish only when the user asks: `git subtree push --prefix=src/third-party/imgui-bevel git@github.com:lukas-hosek/imgui-bevel.git imsdr`. Merging `imsdr` into `main` is a separate step, as the user says
- Bring in changes made elsewhere: `git subtree pull --prefix=src/third-party/imgui-bevel git@github.com:lukas-hosek/imgui-bevel.git main`
- Never use `--squash` on this prefix: `subtree split` and `push` rely on the full history

## Design rules that are easy to break
- The app uses the normal system title bar. Don't build the custom title bar with tabs, but stay ready for it: keep all window chrome in one place, lay the app out in a content rect it is given (never assume it starts at 0,0), and keep the SDR view one top-level object
- Every frequency shown is RF at the antenna, with the converter offset applied. Tuner frequencies appear only in the converter and SDR settings popovers
- Demodulators never see hardware formats: they get only the cf32 DSP stream
- A producer never waits for a consumer: a push to a full queue fails at once, and only that consumer loses the block
- No locks, allocation or file access in the USB, front-end and demodulator threads. Files are written by disk threads only
- The UI never calls into a running module: it sets the desired state, and the module's thread applies it between blocks
- The spectrum FFT runs on the main thread for now. Keep its code independent of frames, so that it can move to its own thread
- Oscillator phase is a 64-bit integer or double, never float32
- Stopping, removing a module or quitting always finishes a recording cleanly
- The Bias-T of any SDR is never saved or restored: every source begins with it off, so that it never powers an antenna that shorts DC by surprise
- Mouse only: no keyboard shortcuts, no context menus

## Coding guidelines
Every source file starts with this header:
```cpp
// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
```
- Write human-readable, self-explaining code.
- Use self-explaining names for variables and classes.
- Use namespaces to separate logical parts of the program.
- Use virtual interfaces where a class has, or is expected to have, more than one implementation, or where callers should depend only on the contract (e.g. `IIqSource`).
- Prefer methods to free helper functions if the routine logically belongs to a class.
- Do not use anonymous namespaces. They add unnecessary visual clutter to the code. Give file-local symbols specific names that are unique in their namespace, and check types, inline functions and templates with a search: the linker doesn't report when two .cpp files define them differently
- Add short comments to non-trivial code sections. Explain **why, not how**
- Do not duplicate code. Design UI controls, DSP blocks and the like so that they can be reused: no dependencies on one particular caller, and generic controls go in imgui-bevel. Don't add options or abstractions before something needs them
- Use `override` on every overriding method, and `final` on every class not meant to be derived from. Use `const` for methods, references, pointers and locals that don't change, but not for by-value parameters or data members
- Ownership: a plain member or `std::unique_ptr` where there is one owner, which is the normal case. Where ownership is really shared, derive from `base::RefCounted` and hold it with `base::Ref`. Don't use `std::shared_ptr`
- The last `base::Ref` can go away on any thread. If that may be a processing thread, releasing the object must not lock or free memory: blocks return to their pool instead

### Formatting
There is no `.clang-format` for ImSDR's own code; follow these rules by hand. Don't run clang-format on it.
- Indent with tabs, 4 columns wide. Lines are at most 120 columns
- Allman braces: every opening brace on its own line, for namespaces, classes, functions, control statements and multi-line lambdas
- Don't indent the contents of a namespace. Access specifiers (`public:`) sit at the level of the class
- Pointers and references bind to the type: `const Block& block`, `float* samples`
- Continuation lines are indented by one tab, not aligned to the opening bracket
- Don't align declarations, assignments or comments into columns

### Naming conventions
- Namespaces: lowercase `namespace dsp`
- Interface classes: IPascalCase `class IIqSource`
- Implementation classes: PascalCase `class HackRfSource final : public IIqSource`
- Local variables and parameters: camelCase `int channelCount;`
- Member variables: prefixed by underscore `IIqSource& _source;`
- Fields of plain data structs: camelCase with no underscore
- Free functions, member functions and member types: PascalCase `void SetCenterFrequency(double hz);`
