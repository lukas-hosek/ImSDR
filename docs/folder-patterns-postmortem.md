# Folder patterns: a postmortem

The folder of a recording in ImSDR is typed like its name, and both can contain macros: `~/ImSDR/Recordings/{year}-{month}` sorts the recordings by month. This is what the problem was, how it was solved, and what was left out. The work was done on the branch `folder-templates` in January 2027. How the code works today is also in [interfaces.md](interfaces.md#writing-files), more briefly.

**In short:** replacing macros in a text is simple. What took thought is what happens around it.

- **A path isn't just a text.** It is split into folders before the macros are filled in, so that a `/` or `..` in a radio's label can't send a recording somewhere else.
- **The macros belong to the modules.** The code that replaces them knows none. The tooltip and the recording use the same list, so the tooltip can't promise a macro that doesn't work.
- **A folder worth typing is worth keeping.** It was lost with the radio that it was set in. So a new radio is now set up like the last one, and that in turn led to smaller bookmarks.

![The folder of a radio's recordings, with the tooltip that lists its macros](features/folder-patterns.png)

## Contents

1. [The problem](#the-problem)
2. [The solution](#the-solution)
3. [What followed from it](#what-followed-from-it)
4. [Results](#results)
5. [What was decided against](#what-was-decided-against)

## The problem

ImSDR records the audio of a radio, the frames of the Metop satellites, and the baseband of the SDR. The name of each file came from a pattern such as `{date} {time} {mode} {freq}`. The folder was a drop-down list with the folder in use, the default one, and "Other folder…", which opened the system's dialog.

So all recordings of a radio ended up in one folder. To sort them by month or by day, one had to pick another folder each time. A folder whose path was known couldn't be typed either.

## The solution

The row is now a text field with a small `...` key, which opens the dialog. It is the same in all three places: the popovers of Radio and MetOp AHRPT, and the window of the baseband recorder.

### Three layers

| Layer | What it knows |
|---|---|
| `base::ExpandMacros()` | How to replace `{name}` by a value. No macro by name |
| `io::ExpandFileName()`, `io::ExpandFolder()` | What a file name and a path may contain |
| `RecordingMacros()` of each module | Its macros: the name, the help for the tooltip, and a function that gives the value |

All modules have `{date}`, `{time}`, `{year}`, `{month}`, `{day}` and `{freq}`. Radio adds `{rate}`, `{mode}` and `{label}`, MetOp AHRPT `{label}`, and the baseband recorder `{rate}` and `{format}`. A new macro is one entry in one module.

### Filling in a folder

- **Split first, then replace.** The label `Jazz/Rock` gives one folder, `Jazz_Rock`, and not two.
- **Only parts with a macro are cleaned up.** A name that Windows wouldn't allow is changed in those. A part without a macro is used exactly as it is, since it may be a folder that exists, such as `/mnt/IQ: 2026`.
- **The time is that of the first sample**, in UTC, not that of the clock. The name and the folder get the same values, so they agree also around midnight.
- **It happens on the thread that writes the file**, when the file begins. The threads that process the signal have nothing more to do.

### Typing one

`~` is the home folder, and a path that doesn't begin with `/` or `~` is meant from there. An empty field stands for the default. Every key takes effect at once, but nothing is made on the disk until a recording begins, so a half-typed folder does no harm.

The field shows only about 23 characters, and the example above has 33. So the tooltip shows the whole pattern, and below it every macro with its meaning.

## What followed from it

**New radios are set up like the last one.** Folder and name were stored with the radio, so removing it lost them. Now a new one takes them over from the radio used last, or from the one removed last, also after a restart. The same goes for what else one sets up once: for each mode the filter, "Snap to", the AM detector and the AGC. The label, the mode, the squelch and the volume begin afresh, as they belong to one radio or one signal. MetOp AHRPT does the same.

**Bookmarks hold less.** They used to store the whole state of a radio, with the settings of all seven modes, the folder and the name. Now they have the frequency, the mode and the settings of that mode. Applying one changes nothing else. There are two ways to write a state, in full or for a bookmark, but one function reads both.

**AM uses the synchronous detector by default.** It keeps the audio clean while a signal fades. This was decided without a measurement.

**The Python tests run in parallel.** They had begun to take minutes.

## Results

| What was checked | Result |
|---|---|
| Folder `{year}-{month}`, name `{time} {mode} {freq}`, a file dated 2026-01-01 | `2026-01/12-00-09 UTC WFM 100 MHz.wav` |
| Two recordings, just before and after New Year 2027 | the folders `2026-12/31` and `2027-01/01` |
| All macros of each module, in the folder and in the name | all filled in |
| A radio's folder, name and filter changed, the radio removed, ImSDR restarted, a radio added | has all three |
| The `...` key beside the field, at scales of 1, 1.25, 1.5 and 2 | level with it |

An independent review of the patterns found no bugs and four small things, which were fixed. Three of them were gaps in the tests, or too many workers for them. The fourth was the default folder, which wasn't recognized with a slash at its end. What is described under "What followed from it" came after the review, except for the parallel tests, and is covered only by tests and by use.

### The time of the Python tests

On a computer with 16 cores and 32 threads:

| Workers | Time | Memory |
|---|---|---|
| 1 | about 4 min, extrapolated | |
| 4, on only 4 cores | 93 s | 6.9 GB |
| **8** | **77 s** | **12 GB** |
| 16 | 82 to 85 s | 18 to 19.5 GB |
| 32 | over 100 s | 28 GB |

So there is one worker for each core, but never more than 8. The tests that record in real time lost samples while the others kept all cores busy. They now run on their own, in 27 s.

### What it can't do

- A folder that is really called `{date}` can't be used
- The months are those of UTC. In Prague, a recording made in the first hour of a month, or the first two in summer, goes into the folder of the month before
- The recorder's disk meter goes by the part of the folder that exists. It would be wrong if another disk were mounted further down, at a folder that only the macros name
- A folder picked in the dialog replaces the whole text, also the macros at its end

### What wasn't tested

- The system's own folder dialog. The tests use a stand-in for it
- The synchronous detector on short transmissions, such as on the air band, where it first has to lock to the carrier, and where several transmitters may be on slightly different frequencies
- Windows, for which the rules for file names are meant

## What was decided against

**For the row:**

- **The drop-down list, with the macros in "Other folder…".** The dialog can only pick folders that exist, so there would be no place to type a macro.
- **A key without a trough around it.** It would be simpler beside a field, but nearly all other keys of the app sit in one.

**For the folder:**

- **Replacing the macros in the whole path at once.** It is less code, but then a `/` in a label makes folders, and `..` leaves the one that was chosen.

**For the settings of a removed radio:**

- **One folder for all recordings, set in one place.** Two radios could then no longer record into different folders.
- **A key "Save as default".** One more thing to know about, and it is usually remembered only after the radio is gone.
- **Bringing the removed radio back with everything**, also its label, squelch and mode. These belong to the signal that it was tuned to, and are wrong for the next one.

**For bookmarks:**

- **Reading a bookmark without telling that it is one.** In a full state, a missing field means its default. In a bookmark it means "leave it alone". So the reader has to know which of the two it has.
