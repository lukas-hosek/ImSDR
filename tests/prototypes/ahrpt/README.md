# Prototypes for the MetOp AHRPT decoder

They found the parameters of the signal and compared ways to receive it. What came out is in [metop-ahrpt-stream.md](../../../docs/metop-ahrpt-stream.md) and [ahrpt-architecture.md](../../../docs/ahrpt-architecture.md). The recording is `test-recordings/2026-05-09_09-00-24_6000000SPS_1701300000Hz.cs8`, a whole pass of Metop-C.

| File | What it does |
|---|---|
| `anchors.py` | **The receiver that ImSDR is to have**, in windows of 32 frames, from the markers of the frames. Decodes a piece of a recording to CADUs |
| `loops.py` | A receiver as in the textbooks, with a loop for the timing and one for the carrier, to compare. On request with the frame decoder of `anchors.py` |
| `channel.py` | Makes signals with known frames: weak, fading, with lost samples, with errors of the clock and the carrier, or through a narrow span |
| `compare.py` | Both receivers and an ideal one on such signals. A few minutes with 14 jobs |
| `whole_pass.py` | Both receivers on the whole recording, as it is, with samples cut out, or with more noise |
| `decode.py` | The first decoder, block by block, with which the signal was examined |
| `narrow_span.py` | What an RTL-SDR's span leaves of the signal |
| `off_center.py` | What the decoder gets through a narrow span, also when the SDR is tuned beside the signal |

The codes, in both directions, are in [bitstream.py](../../reference/bitstream.py), the reference for the tests of `src/bitstream/`.

Many experiments at once need much memory. Run them with a limit: `systemd-run --user --scope -p MemoryMax=24G -p MemorySwapMax=0 …`
