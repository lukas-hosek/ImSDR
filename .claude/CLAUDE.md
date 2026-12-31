# ImSDR

A software-defined radio receiver for Linux, in C++23 with Dear ImGui, Vulkan and SDL3. The binary is `imsdr`. It receives with the HackRF One, the Airspy R2 and the RTL-SDR, or plays SigMF recordings.

## Documents
- `docs/features.md`: what is implemented, with screenshots in `docs/features/`, what is planned, and the checks by hand that are still open. Update it in the same change as the code: a finished feature moves to Implemented
- `docs/architecture.md`: the design apart from the UI: streams, threads, DSP, recording formats. Read it before working on sources, demodulators or the recorder
- `docs/interfaces.md`: the interfaces of the modules, and how they exchange blocks, settings and status. Read it before adding or changing a module
- Update both in the same change as the code. They describe the current state, not the history: replace what is outdated, don't add a changelog
- Update the `apt install` command in `README.md` when a system package is added or dropped
- Rules that the user gives for working on ImSDR go into this file, not into memory

## Design canvas
"ImSDR — GUI design", https://claude.ai/artifact/2fVgqepxZ9UqzaCMDPEhWG (slug `0d7914b1-a60d-4f31-b5f0-388f19991ea9`), is the source of truth for the UI and its behaviour. Read the plates and notes of a feature before implementing a piece of its UI, and say so when the code has to depart from them.
- Read it with `list_files` and `read_file`: `read_artifact` doesn't show its content. `project/canvas.json` has the pages, the titles of the plates and all notes. Each plate is `project/<Name>.dc.html`
- Every feature has a page of its own, whose name tells its state:
  - **"<Feature> · implemented"**: the app works like this, and the plates and notes match it. Their titles begin with a ✓. The canvas opens on "Basic design" (`basic`): the window, the top bar, the sidebar, the spectrum and the waterfall, the offset lock, Display, the status bar and quitting. Its first plate, `Hybrid`, is an interactive mock of the whole app
  - **"<Feature> · planned"**: designed, or only an idea, but not built. Its titles have no ✓
- The way of a design through the canvas:
  1. A newly designed feature, large or small, gets a page "<Feature> · planned" with all its plates and notes. A plate that changes existing UI starts as a copy, under a new name: the "· implemented" pages and the mock stay as the app is until the feature is built
  2. Once the feature is finished, its plates and notes are brought in line with what was really built
  3. A large feature keeps its page, renamed to "<Feature> · implemented". The plates and notes of a small one move to the pages that they belong to, in place of what they change there, and its page is removed. Either way, the plates get their ✓, and the mock and the other pages that show the change follow
- Plates have letters, A, B, C, that count within their page and can change. In code and documents, name a plate by its file instead, such as `StatusTooltip`
- Keep a page small, as one with many plates loads slowly: no second plate for what one that can be clicked already shows
- Change it only when the user asks, or where the stages of a large feature say so.
- The canvas is `locked` only to keep the user from accidentally editing the canvas while viewing. You can edit it freely.
- The app has the sizes of the plates, also of the text: a font size means the same in both. The `design-sync` skill implements a plate, compares it with the app, and brings the canvas up to date

## Large features
A large feature, one with new UI or several steps, is built in these stages; in doubt, ask the user. `<feature>` is a short name such as `airspy`, the same for the branch and the files.

1. **Branch:** `<feature>`, from an up-to-date `main`. Everything of the feature is committed there.
2. **Design:**
   - On the canvas, a page "<Feature> · planned": plates that mock the UI at the app's sizes, and notes on its behaviour, the decisions and what is still open. A plate that changes existing UI starts as a copy of the implemented one
   - `docs/<feature>-architecture.md`, with the internals: threads and data flow, DSP and its numbers, the classes and interfaces that are added or changed, file formats, how it will be tested, and wherever there is a choice, the options with a recommendation
   - Build prototypes freely, such as of an algorithm in numpy: to check a design, to compare the options, and to make the data that the C++ code will be checked against. What they show goes into the architecture file, and a prototype that checks the C++ code becomes its reference in `tests/reference/`. Install the Python packages they need, and ask the user to install system packages where that would help
   - Go through the open questions with the user until they are happy with both
3. **Plan**, once the user is happy with the design: `docs/<feature>-plan.md`, in the form below. Its steps follow the order of the work. Each is one commit, with the automatic tests that show that it works. The plan says when the review comes.
4. **Implementation**, on the user's go. First commit the architecture file and the plan. Then work through the steps without waiting, unless a decision is the user's. For each step:
   - Write the code and its tests. Run them and all earlier tests: they pass, and the build has no warnings. Check UI with the `gui-test` skill and against the plates
   - Bring architecture.md, interfaces.md, the `gui-test` skill and the code of `tests/long_run` up to date with the change
   - Tick the step, with what was checked and measured, and update **Progress**
   - Commit, on the branch. Never push
   - A departure from the plan goes into its table of deviations when it is decided. Ask first if it changes what the user decided or what the canvas shows
   - A check that can't be run is never ticked: it goes to the checks for the user
5. **Review:** the `reviewer` agent reviews the work independently. Give it the range of commits, the plan and the architecture file, but not your view of the code. Usually it reviews the whole branch once, as the plan's last step; a really large feature gets a review after each step. Fix what it finds in a commit of its own, and write in the plan what it found, what was fixed, and what was rejected and why.
6. **Handover:** tell the user what is done and what to try. They use the feature for a while.
7. **Wrap-up**, on the user's go:
   - First of all, while the architecture file and the plan are still there, write a postmortem document, `docs/<feature>-postmortem.md`, for a reader who doesn't know the feature. The postmortem should contain:
     - A simple explanation of what the problem is
     - Which algorithm was chosen to solve it, and why
     - How it performed, with tables and measurements, also what it can't do and what wasn't tested
     - The other approaches that were explored, and why they weren't chosen
   - Bring the canvas up to date with the `design-sync` skill: the plates and notes of the feature's page show the app as it is and get their ✓, and the page is renamed to "<Feature> · implemented". The mock and the other pages that show the change follow
   - Move the feature to Implemented in `docs/features.md`, with a screenshot of its UI
   - Check that architecture.md and interfaces.md have everything of the architecture file that is still true, except what is in the postmortem. Link the postmortem from `docs/features.md` and architecture.md. Then delete the architecture file and the plan, and move the checks for the user that are still open to `docs/features.md`
   - Commit
8. **Merge**, when the user agrees: merge the branch into `main`, fast-forward, and push `main`. If `main` has moved on, ask whether to merge or rebase.

The plan:
```markdown
# <Feature>: plan

Design: the canvas page "<Feature> · planned" and [<feature>-architecture.md](<feature>-architecture.md).

**Progress:** 2 of 6 steps done, working on step 3.

## Steps
- [x] **1. <What it builds>.** <What it does, in a few lines.>
  *Tests:* <the automatic tests that show that it works>
  *Done:* <what was checked and measured, and what turned up>
- [ ] **2. …**
- [ ] **6. Review** of the whole branch by the `reviewer` agent.
  *Done:* <what it found, what was fixed, what was rejected and why>

## Deviations from the plan
| Step | The plan said | Done instead | Why |
|---|---|---|---|

## Checks for the user
- [ ] <What no automatic test can tell>
```

## Small features
Everything that isn't a large feature: fixes and small changes, without a branch, a plan or a review.
- Don't run every test: run only those of the code that changed, and of what depends on it
- If the UI changed, suggest bringing the design canvas up to date once the work is finished. If the feature has a "· planned" page, this moves its plates and notes to the pages that they belong to, and removes it

## Git
- A commit message is one line in the past tense, such as "Added PulseAudio support". No body, and no co-author or other attribution lines
- Apart from the stages of a large feature, the user makes the commits: leave finished work uncommitted and say what changed. Commit only when asked
- Don't rewrite history, force-push or discard changes, unless the user asks for exactly that
- Don't rebuild or run tests for a fast-forward merge: `main` gets the same commit that the branch has

## Build and test
- `cmake --workflow --preset app` builds only the app, `build/imsdr`, on which `.vscode/` relies. `--preset default` builds and runs all tests, and `thread` and `address` do it with sanitizers. Don't build at -O0: DSP is too slow there
- ThreadSanitizer crashes at startup on this kernel unless address randomisation is off. CTest sees to it; by hand, use `setarch -R`
- `./build/imsdr --vulkan-validation` reports Vulkan mistakes on stderr. Run it after every change to Vulkan code: it must stay silent. It finds missing barriers only for buffers that are bound, such as those of the spectrum's FFT, not for those that shaders reach by address
- Use Python freely, in `.venv/bin/python`. Install packages without asking, and pin them in `requirements.txt`
- **The system disk is failing**, since 2026-12-19 and until the user says that it was replaced. It's nothing serious: everything is backed up, and a replacement is on its way. So build in `build/` and write to it as usual, large files too. Only if a recording loses samples, look for "hard resetting link" in `dmesg -T` first

### Tests
- One C++ test program per library in `src/`, and `panels` for the panels of all modules, with `TEST` and `CHECK` from `tests/support/Test.hpp`. `test_<library> <text>` runs only the tests whose names contain the text. Every test program names the tests that failed, also in its last line
- DSP routines have no scalar C++ version. Their reference is numpy code in `tests/reference/`, compared with the C++ output through `imsdr_dsp_tool` (fixture `run_dsp`). Add every new routine to `imsdr_benchmark`
- Compute shaders are tested the same way with `imsdr_gpu_tool` (fixture `run_gpu`), on the real GPU and on `llvmpipe`, with Vulkan's validation
- In `tests/support/`: `AllocationCounter.hpp` checks that a processing thread doesn't allocate; `ImGuiTester.hpp` clicks, drags and types in ImGui without a window, also to test imgui-bevel's controls, which have no tests of their own; `FakeHackRf.hpp`, `FakeAirspy.hpp` and `FakeRtlSdr.hpp` stand in for the devices
- With the real devices, `imsdr_hackrf_tool <seconds>`, `imsdr_airspy_tool <seconds>` and `imsdr_rtlsdr_tool <seconds>` report every lost sample. Never switch on a Bias-T unless the user says so: it puts voltage on the antenna port. Real signals here: FM stations in stereo with RDS on 94.6 and 95.7 MHz, in mono on 92.6 and 96.6 MHz. With 88.2 MHz in the span, they can overload the Airspy R2 even at its default level of 10: use 8
- `tests/signals/` writes SigMF files with known signals, `band.py` one of every kind. `test_recording.py` kills recordings and fills their disk, and checks the files; `IMSDR_LARGE_TESTS=1` adds one of 4.4 GB
- Check every UI change with the `gui-test` skill, and keep its SKILL.md up to date with the app. It needs the window's title to be exactly `ImSDR`, and the app to honour `XDG_CONFIG_HOME`

### Long run
`tests.long_run` uses the app at random for hours, with the real HackRF. It is a task of its own, which the user starts, and not part of testing a change.
- By default, don't run it, offer it, put it in a plan or its checks for the user, or report that it wasn't run
- Offer it, once, when the work is finished, only if the change has a real risk of a problem that shows only after a long time, such as memory that grows, or samples lost because of expensive DSP. Name that risk. Touching threads, sources, recordings or the session isn't a reason by itself
- Do keep its code up to date: `tests/long_run/controls.py` with the layout, and an action in `user.py` for every new feature. That doesn't call for a run

## Stack
- C++23 as GCC 13.3 has it: no `<print>` (use `std::format`), `<generator>`, `ranges::to` or deducing `this`. CMake 3.28
- Vulkan draws and computes, with our own FFT in a compute shader. The SIMD code is our own too, not a library's. Minimum CPU: AVX2 and FMA
- Glaze for JSON: include it only in .cpp files, as it compiles slowly, and read with `error_on_unknown_keys = false`. Its version is pinned, as new major versions may drop GCC 13
- Dependencies are git submodules in `src/third-party/`, pinned to a release tag, rather than system packages. The exceptions: libhackrf, libairspy, librtlsdr and libusb come from the system, and imgui-bevel is a subtree

## Source structure
```
src/
  main.cpp
  app/          startup and main loop, session save/restore
  base/         intrusive refcounting, buffer pool, lock-free queues, math and unit helpers
  dsp/          IqBlock, NCO, FIR, decimation, DC block, IQ balancer, resampler, slice extraction, demodulation, stereo, RDS
  bitstream/    what comes after the symbols: convolutional codes, Reed-Solomon, randomizer, frames of CCSDS
  gpu/          Vulkan device, compute pipelines, spectrum FFT, waterfall history
    shaders/
  audio/        mixer, IAudioOut and its implementation SdlAudioOut
  io/           SigMF reading and writing, WAV
  modules/      interfaces and shared classes: IModule, IIqSource, IDemodulator, ITunable, IRecordable, module registry, processing thread
    panels/     IModulePanel, the panel registry, and rows and texts that several panels have
    sources/    sdr/ (what every SDR needs), hackrf/, airspy/, rtlsdr/, player/ (a source but not an SDR)
    demods/     radio/, metop_ahrpt/
    recorder/
  engine/       Receiver: active source, demodulators, converter, span rules, bookmarks
  ui/           main view, top bar, sidebar, spectrum, waterfall, status bar, popovers
  platform/     SDL window, input, window chrome, OS paths and other OS-specific code
  third-party/
```
- Each folder is a CMake library target, so that a wrong include fails the build, and a namespace of the same name: `dsp/` is `namespace dsp`. `src/CMakeLists.txt` defines `imsdr_add_library()`; each folder's `CMakeLists.txt` lists its sources and the libraries it may use
- Dependencies point one way: `base` <- `dsp` <- `audio` <- `modules` <- `engine` <- `ui` <- `app`. `bitstream` depends only on `base`, and `modules` uses it beside `dsp`. `gpu`, `audio`, `io` and `platform` never include anything from `modules` or above
- `base`, `dsp`, `bitstream` and `io` never include ImGui, SDL or Vulkan, so that the signal path runs and is tested without a window
- Algorithms go in `dsp/` and `bitstream/`, and the wiring that connects them to streams, audio and settings in `modules/`
- A module owns its UI, in separate files and libraries: `HackRfSource.cpp` (`imsdr_hackrf`) talks to the device, `HackRfPanel.cpp` (`imsdr_hackrf_panel`) draws its settings
- What every SDR needs is shared in `sources/sdr/`, never copied into a device's source
- `base/` gets only what the standard library doesn't do

## Design rules that are easy to break
- The app uses the system's title bar. Stay ready for one of its own, with tabs: keep all window chrome in one place, lay the app out in a content rect it is given, never assuming that it starts at 0,0, and keep the SDR view one top-level object
- Every frequency shown is RF at the antenna, with the converter's offset applied. Tuner frequencies appear only in the popovers of the converter and the SDR's settings
- Demodulators never see hardware formats: they get only the cf32 DSP stream
- A producer never waits for a consumer: a push to a full queue fails at once, and only that consumer loses the block
- No locks, allocation or file access in the USB, front-end and demodulator threads. Only disk threads write files
- The UI never calls into a running module: it sets the desired state, and the module's thread applies it between blocks
- The spectrum FFT runs on the main thread for now. Keep its code independent of frames, so that it can move to a thread of its own
- Oscillator phase is a 64-bit integer or a double, never a float
- Stopping, removing a module or quitting always finishes a recording cleanly
- The Bias-T of an SDR is never saved or restored. Every source begins with it off, so that it never powers an antenna that shorts DC by surprise
- Mouse only: no keyboard shortcuts, no context menus
- No backward compatibility before the first public release: change file formats and settings freely, with no migrations, and no tests or comments about files of older versions. A missing field still gets its default and an unknown one is ignored, and a damaged file still loads what can be read

## Portability
Linux comes first, and a Windows port is planned. Don't build for Windows yet, but don't make it harder.
- OS-specific code lives only in `platform/`, in `audio/` behind `IAudioOut`, and in the hardware sources. CMake chooses the implementation by file, rather than `#ifdef`s spread through the code
- No POSIX or Linux headers (`unistd.h`, `sys/*`, `pthread.h`) elsewhere: use `std::filesystem`, `std::jthread` and `std::chrono`
- Standard C++ only, no GNU extensions, so that MSVC can compile it. GCC builtins and SIMD intrinsics are wrapped in `base/`, and nothing else uses them directly
- Fixed-width types for sample counts, frequencies and file offsets, as `long` has 32 bits on Windows. Files are opened in binary mode, with a `std::filesystem::path`
- Ask `platform/` for the config and recording folders; never build `~/.config` paths elsewhere

## imgui-bevel
The user's own library of bevelled ImGui controls (github.com/lukas-hosek/imgui-bevel), a git subtree in `src/third-party/imgui-bevel`, developed here on its `imsdr` branch. Every UI control comes from it. Read its own `.claude/CLAUDE.md` before changing it.
- Change it freely when ImSDR needs a control, a fix or a new look, and commit it like ImSDR's own files. Generic controls belong in it, not in ImSDR. Keep it free of ImSDR: no ImSDR names, includes or examples
- wifiscan develops it too, on its `wifiscan` branch, and the branches meet in `main`. Don't break existing controls. Their look may change: the user brings wifiscan in line
- Push only when the user asks: `git subtree push --prefix=src/third-party/imgui-bevel git@github.com:lukas-hosek/imgui-bevel.git imsdr`. Merging `imsdr` into `main` is a separate step, when the user says
- Changes made elsewhere: `git subtree pull --prefix=src/third-party/imgui-bevel git@github.com:lukas-hosek/imgui-bevel.git main`. Never `--squash` on this prefix: `subtree split` and `push` need the full history

## Code
Every source file starts with:
```cpp
// SPDX-License-Identifier: MIT
// ImSDR - copyright (c) 2026 Lukas Hosek
```
- Virtual interfaces where a class has, or will have, more than one implementation, or where callers should depend only on the contract, such as `IIqSource`
- Methods rather than free helpers, when the routine belongs to a class
- No anonymous namespaces. Give file-local symbols specific names that are unique in their namespace, and check types, inline functions and templates with a search: the linker doesn't report two .cpp files that define them differently
- No duplicated code. Make controls and DSP blocks reusable, with no dependency on one caller; generic controls go into imgui-bevel. No options or abstractions before something needs them
- `override` on every overriding method, and `final` on every class not meant to be derived from. `const` for methods, references, pointers and locals that don't change, but not for by-value parameters or data members
- Ownership: a plain member or `std::unique_ptr` for one owner, which is the normal case. Where ownership is really shared, derive from `base::RefCounted` and hold it with `base::Ref`; never `std::shared_ptr`. The last `base::Ref` can go away on any thread: if that may be a processing thread, releasing must neither lock nor free memory, which is why blocks return to their pool
- Comments: short, on non-trivial code, explaining why, not how. Only those that the code would have if it were written from scratch: none that repeat at a declaration what the implementation says, flag a special case everywhere it touches, or tell the history of the change ("no longer", "since"). Reread each new comment as someone who never saw the diff

### Formatting
There is no `.clang-format` for ImSDR's own code; don't run clang-format on it.
- Tabs, 4 columns wide, and lines of at most 120 columns. A continuation line is indented by one tab, not aligned to the opening bracket
- Allman braces: every opening brace on a line of its own, also for namespaces, classes and lambdas of several lines
- The contents of a namespace aren't indented. Access specifiers sit at the level of the class
- `*` and `&` bind to the type: `const Block& block`, `float* samples`
- No alignment of declarations, assignments or comments into columns

### Names
- Namespaces in lowercase, interfaces `IPascalCase`, classes, functions and member types `PascalCase`
- Local variables and parameters `camelCase`, data members `_camelCase`, fields of plain data structs `camelCase` without the underscore
