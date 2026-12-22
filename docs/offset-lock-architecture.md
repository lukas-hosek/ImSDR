# Offset lock: architecture

Design: the canvas page "Offset lock · proposal", plates LOCK1 to LOCK4 and their notes. Plan: [offset-lock-plan.md](offset-lock-plan.md).

A key in the top bar locks the radios and the recorder's slice to the SDR's centre. While it is on, whatever tunes the SDR moves all of them by the same amount. A right drag then lands the selected module on its own grid.

In the code this is the **offset lock**, because "lock" alone already means the SDR lock of a recording: `LockHolder()`, `UpdateLock()`, `SetLock()`.

Nothing changes in the sources, the modules, the DSP or the threads. The engine calls `ITunable::SetCenter()` a little more often, and the UI computes another centre for a drag.

## Engine: `engine::Receiver`

```cpp
// While it is on, everything that is tuned keeps its distance from the SDR's centre when the SDR is tuned. With a file
// it has no effect.
void SetOffsetLock(bool isOn);
bool HasOffsetLock() const;
```

`TuneSdr()` is the one place that does it:

```cpp
UpdateLock();
if (!CanTune())
	return;
const double previous = CenterFrequency();
Tune(_converter.ToTuner(centerHz));
if (_hasOffsetLock)
	ShiftBands(CenterFrequency() - previous); // as far as the SDR really got
```

`ShiftBands()` calls `SetCenter()` on everything in `Tunables()`.

### What tunes the SDR

| Cause | Calls | With the key on |
|---|---|---|
| The SDR's dial, a typed frequency, a right drag, a Baseband bookmark | `TuneSdr()` | everything moves along |
| A radio's dial or bookmark, inside the span | `TuneBand()`, which doesn't reach `TuneSdr()` | only this radio moves |
| The same, past the edge | `TuneBand()`, which calls `TuneSdr()` | the SDR moves just enough, and everything else by as much. Then `TuneBand()` puts the radio where it was meant to go |
| A tag dragged in the spectrum | `MoveBand()` | only this one moves, up to the edge |
| Another source, a file, a restored session | `Tune()` directly | the radios stay on their stations, unless the span rule has to move them: into the span of a file, where they then stay when the SDR is back, as today |
| Another converter | `SetConverter()`, which moves the bands itself | as today |
| The SDR is locked by a recording, or a file is played | `CanTune()` is false | nothing moves |

### Decided: shift, don't store distances
- **A, shift (chosen):** each retune moves the bands by the distance that the SDR moved. The engine keeps nothing but the on/off state.
- **B, store:** each module's distance is stored when the key is pressed, and its frequency is calculated from it. Every other way of moving a band would then have to update that distance: its dial, its tag, a bookmark, the span rule, a new radio.

With A, whatever moves a band by itself sets its new distance without any code for it. This includes the span rule: if a lower sample rate pushes a radio inwards, it stays there when the rate goes up again, as today.

A doesn't drift. The tuner, the LO, every dial and every grid are in whole Hz, and sums of whole Hz are exact in a `double` far beyond 100 GHz.

### Special cases
- **The end of the SDR's range:** the SDR stops, and the bands move only as far as it did.
- **The recorder in Full mode:** its slice doesn't show, but it moves along too. So it is at the same distance when Slice is switched on.
- **A band wider than the span:** its centre moves along like any other.
- **Below 0 Hz:** with the SDR near the lower end of its range, a radio can get a negative frequency, as it can today by dragging its tag there. The dial shows a minus sign.

### Audio
The radio's thread needs no change. It compares its own RF with the RF that each block is marked with. For the few blocks that are still marked with the old centre, a radio that has already moved receives its new frequency from the old span, or whatever is there if that lies outside. From the first block with the new centre on, it is back at its old distance. Up to one USB transfer can be marked wrongly around a retune, as today.

Each step is a new frequency for the radio, so its RDS starts afresh, and a recording of the radio goes on, as when it is tuned with its dial.

## Session
`SavedReceiver` gets `bool offsetLock = false;`. The key's state belongs to the receiver, like the converter, and not to `ViewState`. `LoadState()` tunes with `Tune()`, so restoring a session with the key on moves nothing. Bookmarks don't store it.

## Right drag: `ui::SpectrumNavigation`

```cpp
// The grid of a band that moves along with the span's centre, which a drag of the span lands it on
struct SpanGrid
{
	double offset = 0; // Hz, from the span's centre to the band's
	double step = 1; // Hz
	modules::FrequencyRange centers; // where the span's centre can be

	// The nearest centre to the wanted one that puts the band on its grid. None if no step lies in the range.
	std::optional<double> Nearest(double center) const;
};
```

- `Nearest()` rounds `(center + offset) / step`, and limits it to the steps whose centre lies inside `centers`. So at the end of the SDR's range, the drag stops at the last step instead of taking the radio off its grid.
- `HandleMouse()` gets a `std::optional<SpanGrid>`. With a grid, `DragSpan()` returns nothing until `ImGui::IsMouseDragging()` says that the mouse has gone 6 px, as `BandOverlay` does for a tag. Then it returns `Nearest()` of the centre that the drag has reached so far, unrounded. So the first step brings a radio that is off its grid onto it, and moving the mouse back to where the drag began restores the first frequency, if the radio was on its grid there.
- Without a grid, a drag is exactly as today: it begins at once, in steps of 1 kHz or finer.
- `OffsetLockKey::DragGrid()` makes the grid if the key is on and the selected module has an `AsTunable()`: its `SnapStep()`, its distance from `CenterFrequency()`, and `CenterRange()`. `MainView` hands it to `SpectrumView::Render()`, which passes it on.

**Recommended: the snapping stays in the UI**, as it does for a dragged tag, where `BandOverlay` snaps and `Receiver::MoveBand()` only knows the limits. The other way would be a `Receiver::DragSpan()` that knows the selection and the grid. But the UI would still have to know whether there is a grid, because of the 6 px, so the rule would be in two places.

## The key: `ui::OffsetLockKey`
A small class of its own, like `ConverterPicker`, so that it can be tested without a GPU. `MainView::RenderTopBar()` draws it after the second dial.

- On: latched, with the closed padlock. Off: the open one.
- With a file it is greyed out and keeps its look. Its tooltip is then "Not used with a file: its centre can't move", and otherwise "Lock radios and the slice to the SDR's centre".
- While a recording locks the SDR it can still be pressed.

## imgui-bevel
- **`icons::DrawPadlock` and `icons::DrawPadlockOpen`:** the shapes of the plates, in a square of 16 units that is 15 px wide in a toolbar key. The body is the same in both. Closed, the shackle reaches the body on both sides; open, it is raised by 0.8 units and ends in the air on the right. `Bevel::DrawPadlock()`, the small one on a locked dial, shares the code.
- **Decided: a key can have two icons, and swaps them by itself.** `KeySpec` gets `IconPainter iconOn{nullptr};`, the icon while the key is latched on, or null for the same one. `KeyGroup` knows which keys are on, so the app has nothing to keep in step. The other way would have needed no change of the library: `SetKeys()` with the other icon at every change, for which the app has to remember what it has set.

## Tests
- **Engine**, in `DemodulatorsTest`, `BookmarksTest`, `ReceiverTest` and `ReceiverStateTest`:
  - both examples of the request: 100 to 105 MHz takes a radio from 102.8 to 107.8 MHz, a second radio and the slice by 5 MHz too;
  - off, everything is as before;
  - a radio past the edge with its dial, and with a bookmark: it lands exactly, and the others move as far as the SDR; inside the span, only it moves;
  - a Baseband bookmark;
  - the end of the SDR's range; a locked SDR; a converter that mirrors;
  - the recorder in Full mode keeps its slice's distance;
  - another SDR, and a file and back: the radios stay, and so does the state of the key;
  - a thousand retunes back and forth end at exactly the frequencies where they began;
  - the session keeps the state, and is off without it. Restoring it moves nothing.
- **Drag**, in `SpectrumNavigationTest`:
  - `SpanGrid::Nearest()` with the numbers of LOCK3: from 100.625 MHz with a radio at 102.8 on 100 kHz, the steps are 100.725, 100.825 and so on; also off the grid, at both ends of the range, and with no step inside it;
  - 5 px move nothing and 7 px do; back at the start, the first frequency is back;
  - without a grid, a drag begins with the first pixel. The tests that are there now stay as they are.
- **Key**, a new `OffsetLockKeyTest`: a click toggles the receiver's lock; with a file it can't be clicked and says why; it can be pressed while Baseband records.
- **imgui-bevel**: a key with an `iconOn` draws the right icon, also greyed out.
- **By hand, with the `gui-test` skill:** the key and the drag against the plates, and a drag with the real HackRF between the FM stations on 94.6 and 95.7 MHz.

`tests.long_run` gets an action that presses the key. The key's place depends on the dial's label, so the action selects a radio first.
