# ImSDR

Software-defined radio receiver for Linux, in C++23 with Dear ImGui. The binary is `imsdr`. The first supported hardware is the HackRF; a baseband file player is the second source.

Status: workspace only, no code yet. Update this file as the build, layout and commands come into being.

## Design
- The design lives in the claude.ai Design canvas "SDR app — GUI options": https://claude.ai/artifact/2fVgqepxZ9UqzaCMDPEhWG (slug `0d7914b1-a60d-4f31-b5f0-388f19991ea9`). It is the source of truth for the UI and its behaviour. **Read the relevant plate and notes before implementing a piece of UI**
- Read it with the claude-artifacts tools `list_files` and `read_file` (`read_artifact` doesn't show its content). `project/canvas.json` has the pages, plate titles and all the notes; each plate is `project/<Name>.dc.html`
- Pages: "Chosen design" (`hybrid`: main window plates A to O, popovers, and the decisions and behaviour notes), "Window & tabs" (`window`), "Popover behaviour" (`popovers`), "Proposed imgui-bevel controls" (`controls`)
- Most Hybrid* plates are thin variants that mount `Hybrid.dc.html`; `Spectrum.dc.html` is the shared spectrum + waterfall
- The controls are designed in the Design System "imgui-bevel": https://claude.ai/artifact/N2LaX7UvqztMoBiP9RSoWe (slug `aa3fb890-278e-4d7f-968a-ef03dbdc9d97`)
- `docs/architecture.md` has the non-UI side of the design: streams, modules, DSP, recording formats. Read it before working on sources, demodulators or the recorder
- Change the canvas only when the user asks. If code has to depart from the design, say so

## Stack
- C++23, GCC 13.3, CMake 3.28. GCC 13 has no `-std=c++26`
  - Available: `<expected>`, `<stacktrace>`, `std::move_only_function`, `views::zip/enumerate/chunk`, multidimensional `operator[]`, `if consteval`
  - Missing: `<print>`, `<generator>`, `<mdspan>`, `<flat_map>`, `ranges::to`, deducing `this`. Use `std::format` for text
- Vulkan for rendering and for compute (FFT, waterfall). SDL3 for the window, input and Vulkan surface. ImGui's SDL3 and Vulkan backends
- Ubuntu 24.04 (Mint 22.3) has no SDL3 package, so it has to be built from source
- libhackrf for the HackRF
- imgui-bevel for every UI control (see below)

## Build and run
Nothing to build yet. `.vscode/` assumes this, so keep to it or change both:
- Build dir `build/`, binary `build/imsdr`
- Build: `cmake -S . -B build && cmake --build build -j$(nproc)`
- Default build type is RelWithDebInfo: DSP is too slow at -O0

## Layout
- `src/`: all source code
- `src/third-party/`: dependencies, as git submodules. The one exception is imgui-bevel, which is a git subtree
- `docs/`: design documents

## imgui-bevel
The user's own library of bevelled ImGui controls (github.com/lukas-hosek/imgui-bevel), a git subtree in `src/third-party/imgui-bevel`. It is actively developed here, on the library's `imsdr` branch.
- Change it freely whenever ImSDR needs a new control, a fix or a new look, and commit it like any ImSDR file. Read its own `.claude/CLAUDE.md` first
- New generic controls belong in the library, not in ImSDR. The canvas's `controls` page proposes the ones ImSDR needs: FrequencyDial, LevelMeter, ScrubBar, SidePanel, Section, Rail, Splitter
- Keep it free of ImSDR: no ImSDR names, includes or examples
- wifiscan also uses and develops it, on the `wifiscan` branch. The branches meet in `main`, so don't break the existing controls or the look of Navy
- Publish only when the user asks: `git subtree push --prefix=src/third-party/imgui-bevel git@github.com:lukas-hosek/imgui-bevel.git imsdr`. Merging `imsdr` into `main` is a separate step, as the user says
- Bring in changes made elsewhere: `git subtree pull --prefix=src/third-party/imgui-bevel git@github.com:lukas-hosek/imgui-bevel.git main`
- Never use `--squash` on this prefix: `subtree split` and `push` rely on the full history

## Design rules that are easy to break
- v1 uses the normal system title bar. Don't build the custom title bar with tabs, but stay ready for it: keep all window chrome in one place, lay the app out in a content rect it is given (never assume it starts at 0,0), and keep the SDR view one top-level object
- Every frequency shown is RF at the antenna, with the converter offset applied. Tuner frequencies appear only in the converter and SDR settings popovers
- Demodulators never see hardware formats: they get only the cf32 DSP stream
- Oscillator phase is a 64-bit integer or double, never float32
- Stopping, removing a module or quitting always finishes a recording cleanly
- Mouse only: no keyboard shortcuts, no context menus

## Coding guidelines
- Write human-readable, self-explaining code.
- Use self-explaining names for variables and classes.
- Use namespaces to separate logical parts of the program.
- Use virtual interfaces where a class has, or is expected to have, more than one implementation, or where callers should depend only on the contract (e.g. `IIqSource`).
- Prefer methods to free helper functions if the routine logically belongs to a class.
- Add short comments to non-trivial code sections. Explain **why, not how**
- Do not duplicate code.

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
