# Prototypes for the MetOp AHRPT decoder

They found the parameters of the signal and compared ways to receive it. What came out is in [metop-ahrpt-stream.md](../../../docs/metop-ahrpt-stream.md) and [the postmortem](../../../docs/ahrpt-postmortem.md). The recording is `test-recordings/2026-05-09_09-00-24_6000000SPS_1701300000Hz.cs8`, a whole pass of Metop-C.

| File | What it does |
|---|---|
| `loops.py` | A receiver as in the textbooks, with a loop for the timing and one for the carrier, to compare. On request with the frame decoder of the other one |
| `compare.py` | Both receivers and an ideal one on such signals. A few minutes with 14 jobs |
| `whole_pass.py` | Both receivers on the whole recording, as it is, with samples cut out, or with more noise |
| `decode.py` | The first decoder, block by block, with which the signal was examined |
| `narrow_span.py` | What an RTL-SDR's span leaves of the signal |
| `off_center.py` | What the decoder gets through a narrow span, also when the SDR is tuned beside the signal |

What the tests need too is there:
- [reference/metop_ahrpt.py](../../reference/metop_ahrpt.py): **the receiver that ImSDR has**, in windows of 32 frames, from the markers of the frames. It also decodes a piece of a recording to CADUs. In the comparisons, it is called "anchors", and "Markers" in the postmortem
- [reference/bitstream.py](../../reference/bitstream.py): the codes, in both directions
- [signals/metop_ahrpt.py](../../signals/metop_ahrpt.py): makes signals with known frames: weak, fading, with lost samples, with errors of the clock and the carrier, or through a narrow span

Many experiments at once need much memory. Run them with a limit: `systemd-run --user --scope -p MemoryMax=24G -p MemorySwapMax=0 …`
