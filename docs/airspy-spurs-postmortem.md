# The Airspy R2's spurs: a postmortem

The Airspy R2 adds lines of its own to the spectrum, and ImSDR removes them while it receives. This is what the problem was, how the final algorithm solves it, and what was tried on the way. The work was done on the branch `airspy-spur-suppression` in December 2026. How the code works today is also in [architecture.md](architecture.md#spur-suppression), more briefly, and everything that was measured about the lines is in [airspy-investigation.md](airspy-investigation.md#lines-of-its-own).

**In short:** the lines come from a small pattern in the converter's samples that repeats exactly. So it can be learned from the samples and subtracted.

- **Finding the pattern was the easy part.** The first version averaged the samples and subtracted the average. At 12 MS/s, that lowered the strongest line by 29 to 33 dB.
- **Leaving the signals alone was the hard part.** An average also contains a little of every station. The final algorithm learns 6144 spectral lines one by one, each with a Kalman filter that knows how much signals disturb it, and subtracts only those that are clearly part of the pattern.
- **It took four versions.** The user's trial and three independent reviews found what the tests hadn't shown.

![The spectrum at 12 MS/s without an antenna signal, above without the suppression and below with it](airspy-spurs-spectrum.png)

## Contents

1. [The problem](#the-problem)
2. [The final algorithm](#the-final-algorithm)
3. [The way there](#the-way-there)
4. [Lessons](#lessons)

In this document, levels are in dBFS of the converter. ImSDR shows 6 dB less, also in the picture above. "Without" means without the suppression. One window is 4.1 ms at 12 MS/s.

## The problem

At 12 MS/s, the Airspy shows a line in the centre, one 2 MHz to each side, and weaker ones at the other whole MHz. They stay where they are when the Airspy is tuned, and are there with a terminator on the antenna port too. With little gain, the strongest is 45 to 50 dB above the noise. A weak station with a line in its channel can't be received cleanly, and a digital signal may not be decoded at all.

The lines have four causes:

| Part of the pattern | Repeats every | What it makes at 12 MS/s |
|---|---|---|
| The processor's clock of 20 MHz | 6 real samples | The lines at −2 and +2 MHz |
| A quarter of the converter's rate, cause unknown | 4 | The line in the centre |
| The tuner's clock of 25 MHz | 24 | The other whole MHz |
| Sending a block over USB, meanwhile the converter reads up to 0.6 steps lower | 4096 | Weak lines beside the strong ones, 5.86 kHz apart |

**What makes them removable:** all clocks in the Airspy come from one crystal. So the four parts together repeat exactly after 12,288 real samples, which are 6144 of IQ or 0.5 ms. Neither the gain nor the frequency changes the pattern.

**What makes it hard:**
- **Each start is different.** The pattern is shifted, and the converter's clock gets into one of two states, A or B. So the pattern can't be stored, and has to be learned while receiving.
- **It drifts.** Within 3 s, a strong line changes by −43 dB of itself. That is little, but enough to matter if it isn't followed.
- **Lost samples shift it.** Often nobody reports them. Subtracting the pattern at the wrong place makes the lines up to 6 dB stronger.
- **It is tiny.** The pattern has at most 4 steps of the converter, and has to be known far more exactly than one step.
- **Signals are in the same samples,** often much stronger than the lines, and sometimes right on top of them.

## The final algorithm

It is synchronous averaging, followed by a Kalman filter for each spectral line. What repeats every 6144 samples can only have 6144 lines, at fixed places 1.95 kHz apart at 12 MS/s. Only the amplitude and phase of each one is unknown.

It runs on libairspy's thread, right after the conversion of the real samples to IQ, so that everything after it is clean, recordings too:

```
learn:     samples -> average of 8 periods -> FFT -> 6144 lines -> Kalman filter for each -> the clear ones
subtract:  samples - table <- inverse FFT, dither, 16 bits <------------------------------- the clear ones
```

It always learns from the samples as they were before the subtraction, so its own work can't mislead it.

### Learning

A window is 8 periods. After each one:

1. **Average and transform.** The 8 periods are added up at each place of the pattern, and an FFT of 6144 gives W, one complex number per line. Each half of the window is weighted with a triangle, so that a strong carrier leaks less onto the lines beside it.
2. **Measure the disturbance.** The first half of the window alone gives H. The pattern is the same in both, noise and signals are not. So the variance V of a line in this window comes from |W − H|². A single difference depends on chance, so V is the mean over the line and two neighbours on each side. It is never less than the line's own difference, smoothed over some windows, nor than the noise of an Airspy without gain.
3. **Update the line L** as a Kalman filter does. U is how uncertain L is, and K the share of the new window:

   ```
   K = U / ((1 − f) V + U)
   L = L + K (W − L)
   U = K V
   ```

   f makes the filter forget, so that it follows the drift. It gives a memory of 0.3 s where only noise is, and up to 9 s under a strong signal. In a window with a station on the line, V is large, so K is small and the window hardly counts: the line stays as it was known before.
4. **Choose the lines to subtract.** The variance of L is tracked too. A line is subtracted only if its power is 10 times that, and only if it isn't stronger than the Airspy's can be: −50 dBFS at the 12 places where the strong lines are, −68 dBFS elsewhere. At low and medium gain, that is 2 to 7 % of the lines. At the highest, the noise hides nearly all of them.
5. **Make the table.** An inverse FFT turns the chosen lines into 6144 samples of IQ, rounded to 16 bits with a fixed random dither. The table is subtracted from the next window. So there is no delay, and only the first window of a run passes as it is.

### Noticing lost samples

If libairspy says how many samples were lost, the place in the pattern moves on by as many. If nobody says so, the lines tell. In each window, every known line gets a vote: does the window get smaller when the line is subtracted? It counts relative to V, and less if a signal is on the line.

- **Most votes against the pattern:** samples were lost, and the learning begins afresh. Each vote is limited, so that a few strong lines don't outvote the many weak ones.
- **More than 2 strong lines or 5 of all lines missing** at about the same time: a loss too. Strong lines can move while the many weak ones say too little.
- **A single line missing** for at least two windows: it was a steady carrier and no part of the pattern. Only this line is given up.

### What it achieves

The strongest line in the inner 95 % of the span, at the lowest gain:

| Rate | State of the converter's clock | Without | With |
|---|---|---|---|
| 12 MS/s | A | −66 dBFS | −99 dBFS |
| 12 MS/s | B | −62 | −91 |
| 10 MS/s | | −85 | −102 |
| 6 MS/s | noisy | −64 | −85 |
| 6 MS/s | quiet | −66 | −92 |

What it does to signals: synthetic ones over the Airspy's real noise and lines, right on the line at −2 MHz, which was known when they came. "Best possible" is with the lines known exactly, and "–" wasn't measured:

| Signal | Without | Best possible | The average, version 2 | Final |
|---|---|---|---|---|
| Strong WFM in stereo, −25 dBFS | 49 dB | 62 | 35 | 62 |
| Weak WFM in stereo, −65 dBFS | 4 | 22 | 21 | 22 |
| QPSK, 18 kBd, −50 dBFS | 16 | 42 | 24 | 42 |
| QPSK, 2.4 kBd, −65 dBFS | 2 | – | – | 34 |

- **Real FM stations** with a line in their channel have 2.3 to 3.1 dB less noise if they are clear, and 0.4 to 1 dB less if they are weak. The others stay the same within 0.5 dB.
- **It costs** 0.62 % of a core at 12 MS/s, on a Ryzen 9 9950X3D.

### What it can't do

- **A steady carrier within about 0.5 Hz of a line** can't be told from one, unless it is stronger than the limits above. An AM station whose carrier is there loses its sound. That isn't only bad luck, as channels are often multiples of 25 kHz: at 12 MS/s, every multiple of 125 kHz from the centre is on a line. Then only the errors of the two clocks keep the carrier off it.
- **A strong signal that is on a line from the start** hides it. The signal is then received as without the suppression.
- **Very slow data** look like a steady carrier: at 300 Bd, a line that is about as strong as they are is given up in up to half of the cases, and at 100 Bd always. It is then received with the signal.
- **While tuning at 12 MS/s with the released firmware,** each retune loses samples, and the lines are back for some windows. With 60 retunes per second, they are there for 22 to 28 % of the time.
- **A few weak lines aren't part of the pattern,** such as those above 745 MHz in the picture. Neither are the lines at 2.5 MS/s, nor what the tuner receives from the crystal.

## The way there

| Version | What it learned | What it was good at | What was wrong with it |
|---|---|---|---|
| 1, `ebf3811` | The average of the samples | The lines were gone | Lost samples in quick succession, short transmissions, and all that was wrong with version 2 |
| 2, `05b80a6` | The same | Lost samples, unless a multiple of 12 | Ghosts of stations after a retune. Strong stations got worse, all the time |
| 3, `6114547` | Each line on its own, by how clear it is | Stations stayed as they are | Strong or many steady carriers, and narrow digital signals |
| 4, `ba2b1ce` | The same, more carefully | All of these | See [above](#what-it-cant-do) |

Before all this, there was a try at the source: an experimental firmware runs the processor at 24 MHz, so that its harmonics fall where they don't disturb. It had mixed results and is on hold. No single clock suits every rate, and the lines with other causes would stay. The suppression doesn't depend on the firmware.

### How long is the pattern?

The first idea was that the strongest lines affect every 6th sample. That was right for those at −2 and +2 MHz, but not enough. Learned on one part of a recording and subtracted from a later one:

| Subtracted | State A | State B |
|---|---|---|
| Nothing | −66 dBFS | −62 dBFS |
| 24 real samples | −90 | −81 |
| 12,288 real samples | −99 | −91 |

48 samples instead of 24 gained nothing. What was left with 24 were the lines beside the strong ones, 24 MHz / 4096 apart. They looked like the work of packing a block, but turned out to come from sending it: they are there without packing too, and the dip lasts as long as a block takes over USB.

**What stayed:** the period of 12,288 real samples. With it, no cause needs to be handled on its own.

### Where to subtract

- **From the converter's samples, before the conversion to IQ:** the obvious place, as the pattern arises there. But only whole steps can be subtracted, and a line of −78 dBFS stayed.
- **In the front-end, where the samples are floats:** exact, but recordings of the full span take their samples before it, and would keep the lines.
- **Right after the conversion to IQ:** chosen. A step of the converter has 8 units there, and with dither the result is as good as exact.

The first dither consisted of evenly spread numbers, multiples of the golden ratio. It made a line of its own at −97 dBFS. Random numbers make none.

### Version 1 and 2: subtracting the average

The first version added up the samples at each of the 6144 places, moved the pattern towards the average of each window with a time constant of 0.3 s, and subtracted it. It was simple and needed a third of the CPU time of the final one. With a terminator on the antenna port, it looked perfect, and it passed all tests.

In the trial with an antenna, each strong station left a ghost at its old place after a drag of the dial. The reason: over 0.3 s, a signal doesn't cancel out completely. About −31 dB of it stays in the average, and is subtracted. After a retune, the station has moved, but this copy is still subtracted at the old place until it fades.

The ghosts only made visible what happened all the time. The copy is also subtracted from the station itself, where it is noise:

- Strong FM stations had at most 35 dB of signal over error in stereo, where the Airspy alone gives 49 to 71 dB.
- A strong QPSK signal far from any line fell from 67 to 28 dB.
- **Weak signals on a line gained a lot,** such as a QPSK signal of −65 dBFS from 1 to 24 dB. There, 3 % of the signal's amplitude is far less than the line. So the suppression was worth having inside channels, and switching it off wherever a signal is found was no way out.

**What stayed:** the window of 8 periods, the table, learning from the untouched samples, and the time constant for lines that nothing disturbs. What had to go was the idea that all that is left in an average is pattern.

### Curing only the ghosts

Beginning afresh with each retune seemed the obvious cure, so it was tried in several ways. This is the strongest false line while the dial is dragged across five synthetic stations, with 60 retunes per second. "Typical" is the median of the windows, "worst" is exceeded in a tenth of them:

| Variant | Typical | Worst | |
|---|---|---|---|
| Without the suppression | −66 dBFS | −66 dBFS | The Airspy's own lines |
| The average, as in version 2 | −66 | −51 | −62 right after the drag, until the ghosts have faded |
| Begin afresh with the retune | −90 | −49 | The old stations are still subtracted until the new pattern is there |
| Begin afresh one window too early | −56 | −46 | Learns from the window in which the stations move |
| Begin afresh, and subtract nothing until then | −90 | −66 | The Airspy's lines flash at each retune |
| Only lines that are clear | −91 | −84 | |
| … and windows weighted by how disturbed they are | −92 | −90 | As without a drag |

- **It needs exact timing** that isn't there: nobody knows in which sample a retune takes effect.
- **Pausing the learning** after a retune was worse than doing nothing, as the ghosts then didn't fade.
- **Above all, it cures only the ghosts,** and not the damage to stations that nobody tunes away from.

**What stayed:** none of the resets. Deciding line by line what is pattern solved both problems at once.

### Version 3: only lines that are clear

A line of the pattern is the same in both halves of a window, a station isn't. That gives each line a variance, and a line is subtracted only if it stands out from it. The Airspy's lines went away exactly as before, though only a few percent of the 6144 were subtracted. The details were found by comparing variants:

- **How to measure the variance:** from all 8 periods, or only from two halves. The halves were as good, and need one more FFT instead of eight.
- **How many neighbours count:** with the line alone, the difference is sometimes small by chance, and pieces of stations were taken for lines. With 8 neighbours on each side, weaker lines of the Airspy stayed, probably those beside stations. 2 were best.
- **How much a window counts:** at first each counted the same. So after about 5 s, a strong station had hidden a line that was known before. Weighting each window by its variance solved that, and is what makes it a Kalman filter.
- **How long to remember:** under signals, memories from 1 to 1000 times 0.3 s were tried on a recording of 40 s. 30 times was enough to keep a line under a strong station, and still short enough for the drift.

With this, signals that came when the lines were known were within 1 dB of the best possible, and a drag left no ghosts.

### Noticing lost samples: four tries

This part changed as often as the learning itself, because each idea of what is normal had its exceptions.

| Try | Idea | Why it wasn't enough |
|---|---|---|
| Prototype | Find by how many blocks of 4096 samples the known pattern has moved | 3 of 8 real losses weren't whole blocks. Learning afresh takes one window, so there is little to gain |
| Version 1 | Compare the 12 strong lines with the pattern, relative to what was usual before | For 9 windows after each restart, nothing was usual yet. With 30 or more retunes per second, the released firmware lost samples in that time, and the lines stayed. And a short transmission of −30 dBFS made it learn the transmission, which left a false line of −51 dBFS |
| Version 2 | Two windows agree with each other, but not with the pattern | A few weak carriers beside some of the lines made it begin afresh 40 to 70 times per second, which disturbed every station. At low gain, the drift did it now and then. A loss of a multiple of 12 samples leaves the strong lines where they are, and wasn't noticed |
| Since version 3 | Does subtracting still help? Every known line votes | |

The last one asks for what matters: if the subtraction still makes the window smaller, all is well, whatever else is going on. It uses all lines, so it also notices what the strong ones can't show.

**What stayed** from the earlier tries: learning afresh, instead of searching for the new place, and judging each window by its own variance, instead of by what was usual before.

### Version 4: steady carriers and narrow signals

Version 3 had been compared with no suppression at all for FM and QPSK, from −15 to −80 dBFS, and was never worse. The third review looked for signals that weren't in that comparison, and found some:

| What went wrong | Why | What solved it |
|---|---|---|
| A carrier of −15 dBFS beside a line: weak signals near it lost up to 20 dB | It leaked onto hundreds of lines around it. They looked like lines of the pattern, turned out not to be, and the learning began afresh, again and again | Each time that single lines make it begin afresh, twice as many have to be missing the next time. And the triangle over each half of the window: the leakage falls with the square of the distance, instead of the distance |
| 80 AM stations: 42 of them got at least 3 dB worse, one fell from 37 to 0 dB | The same, with many weak carriers | The first of these alone |
| QPSK with 2.4 kBd on a line gained nothing | The signal covers only one to three lines, so the mean over five made V too small. The line was given up by chance | V is at least the line's own difference, smoothed over some windows, and one window alone can't give up a line |
| An AM station of −60 dBFS on a line was destroyed, even where the Airspy has no line | Everything up to −50 dBFS could be a line of the Airspy | −50 dBFS only at the 12 strong places, −68 elsewhere |
| After a window of zeros, the lines were there for 2 s | A variance of nearly 0 made it far too sure | The noise of an Airspy without gain is the lowest variance that is believed |

Two of these cures had side effects, which showed only as all measurements were repeated after each change:

- **Allowing more missing lines each time** made it blind for losses in quick succession. While tuning with the released firmware, the lines were there for 83 % of the time instead of 17 %. Counting the 12 strong places separately brought that back to about 20 %.
- **Smoothing the variance** hid such losses too, as a loss looks like a disturbance. So the smoothed value is forgotten when the learning begins afresh.

The price that is left: a loss is noticed 1 or 2 windows later than in version 3. That was accepted, as clean reception matters more than what a drag looks like.

## Lessons

- **Test with real signals from the first day.** A terminator showed the lines best, and hid the worst fault of the first two versions.
- **Measure what is done to the signals, not only what is removed.** The level of the lines was the same in all four versions. What told them apart was the signal over error, compared both with no suppression and with the best possible.
- **"Never worse" needs somebody who looks for the exception.** Each of the three reviews found real faults while all tests passed.
- **Let the algorithm ask for what matters.** The checks that asked "is this unusual?" failed one after the other. "Does it still help?" has held.
- **Take each part out once.** If no test fails, either a test is missing or the part isn't needed. This found several missing tests, and one part that wasn't needed. For two that matter only after a long time, there is still no test.
