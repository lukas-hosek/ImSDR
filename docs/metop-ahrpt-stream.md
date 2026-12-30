# Metop AHRPT: the stream

What Metop-B and Metop-C send on 1701.3 MHz, from the radio signal down to the CADU, the 1024-byte frame that ImSDR's decoder delivers. Images and other products are not a goal. This describes only the signal. How ImSDR receives and decodes it is in [architecture.md](architecture.md#metop-ahrpt), and why it does it that way in [the postmortem](ahrpt-postmortem.md).

**What this is based on**, in this order of trust:
1. **Published specifications**, listed under [Sources](#sources). The slides **[SLD]** by EUMETSAT are the only published source for the details of the modulation. They are marked as an example, so everything taken from them was checked.
2. **The recording** `test-recordings/2026-05-09_09-00-24_6000000SPS_1701300000Hz.cs8`: a whole pass of Metop-C, decoded in numpy down to the packets, whose own checksums fit. Where the documents are silent or contradict each other, the recording decides.
3. **SatDump**, only for comparison: see [SatDump compared](#satdump-compared).

The two documents that define the signal, MO-DS-ESA-SY-0048 (also EPS/SYS/SPE/95413) and MO-IF-MMT-SY-0001, weren't found online. Nothing is missing without them, as the recording decodes without errors. EUMETSAT's User Service gives them out on request.

## Overview

| | Value | Published in | Recording |
|---|---|---|---|
| Frequency | 1701.3 MHz, backup 1707.0 MHz | TD18, SLD | 1701.3 MHz |
| Polarisation | Right-hand circular | TD18 | – |
| Modulation | QPSK, not offset, not differential | TD18, SLD | Confirmed |
| Symbol rate | 7/3 MBd = 2 333 333⅓ per second | SLD, NOAA | Within 12 ppm, without Doppler |
| Pulse shape | Root raised cosine, **roll-off 0.6** | SLD | 0.61 |
| Occupied bandwidth | 3.73 MHz | From the two above | Confirmed |
| Inner code | Convolutional, K = 7, 171/133 octal, punctured to rate 3/4 | TD18, SLD, C130 | Confirmed |
| Mapping to I and Q | **C1 on I, C2 on Q**, C2 not inverted | [Not clearly](#mapping-to-i-and-q) | **Only this decodes** |
| Bit rate after the inner code | 3.5 Mbit/s | TD18, SLD | 3.49991 Mbit/s |
| Frame (CADU) | 1024 bytes, begins with `1ACFFC1D` | TD18, SLD | Confirmed |
| Frame rate | 427.25 per second, one every 2.34 ms | From the two above | 427.24 |
| Randomizer | CCSDS, 255 bits, x⁸+x⁷+x⁵+x³+1, not over the sync marker | TD18, SLD, C130 | Confirmed |
| Outer code | Reed-Solomon (255,223), 4 codewords interleaved | SLD, C131, C130 | Confirmed, in the dual basis |
| Encryption | Possible for AVHRR, AMSU, HIRS and SEM, normally off | TD18 | Off |

```
VCDU, 892 bytes
  -> Reed-Solomon (255,223) x 4      1020 bytes
  -> XOR with the randomizer         1020 bytes
  -> sync marker in front            1024 bytes = CADU     3.5 Mbit/s
  -> convolutional code, rate 3/4                          4.667 Mbit/s
  -> C1 on I, C2 on Q: QPSK                                2.333 MBd
  -> root raised cosine, 0.6         3.73 MHz wide, at 1701.3 MHz
```

There is no interleaver between the two codes, unlike in Metop's old LRPT.

## The radio signal

### Pulse shape

The slides give the filter as a root raised cosine with a roll-off of 0.6, corrected for the NRZ pulse, and a mask for its power. The spectrum in the recording fits 0.61. With 0.6 the fit is off by 0.3 dB, with 0.5 by 0.8 dB. It lies inside the mask at every point where it is above the noise.

**The exact value hardly matters for reception.** The same signal through matched filters with other roll-offs, near the threshold:

| Roll-off of the receiver | Loss |
|---|---|
| 0.6 | – |
| 0.5 | Less than 0.01 dB |
| 0.35 | 0.07 dB |

ImSDR should use 0.6, as that is what is sent.

### Bandwidth and sample rate

The signal is 1.6 × 2.333 = 3.73 MHz wide, plus about ±0.04 MHz of Doppler. A span of 3.8 MHz or more therefore has all of it. TD18's bandwidth of 4.5 MHz is a more generous figure than what the filter lets through.

**A narrower span works too, down to about the symbol rate of 2.33 MHz,** so an RTL-SDR can receive it. The outer parts of the signal repeat what is further in, so cutting them off loses no information. It costs some power, and makes the symbols run into each other, which an equalizer mostly undoes. One second at each of four moments of the recording, as an RTL-SDR with its 2.8 MHz filter would have received it, with the filter shapes from [rtl-sdr-investigation.md](rtl-sdr-investigation.md#usable-span):

| Time | Whole signal | 2.88 MS/s | 2.88 MS/s, equalized | 2.4 MS/s | 2.4 MS/s, equalized |
|---|---|---|---|---|---|
| 18 s | 5.3 dB, 424 of 426 frames | 4.7 dB, 422 | 5.1 dB, 424 | 4.0 dB, **26** | 4.6 dB, 409 |
| 30 s | 7.2 dB, 423 | 6.4 dB, 423 | 7.1 dB, 424 | 5.4 dB, 419 | 6.5 dB, 423 |
| 60 s | 8.0 dB, 426 | 7.1 dB, 426 | 7.8 dB, 426 | 5.9 dB, 426 | 7.2 dB, 426 |
| 289 s | 17.1 dB, 426 | 13.2 dB, 426 | 16.8 dB, 426 | 10.2 dB, 426 | 15.3 dB, 426 |

- With an equalizer, a weak signal loses 0.1 to 0.2 dB at 2.88 MS/s and 0.7 to 0.8 dB at 2.4 MS/s. Without one, it is 0.6 to 0.9 dB and 1.3 to 2.1 dB. The decoder should therefore have one
- Below 2.33 MHz, this first receiver fails, as the line at the symbol rate that gives the timing is gone. With 2.2 MHz, at most 29 of the 426 frames were good, even at 289 s. [ImSDR's decoder](ahrpt-postmortem.md#narrow-spans) doesn't need that line, and still receives strong signals through 2.0 MHz
- This shows only what the span does. The samples came from a HackRF, and no RTL-SDR was tried: its own noise at 1.7 GHz comes on top. A stick without a TCXO can also be off by more than the ±80 kHz in which the carrier is searched: 50 ppm are 85 kHz

`tests/prototypes/ahrpt/narrow_span.py` makes these numbers.

### Frequency offset and Doppler

| | |
|---|---|
| Doppler, highest possible | ±37 kHz (±22 ppm), from the orbit at 817 km |
| Tolerance of the satellite's carrier | ±25 ppm = ±43 kHz (TD18) |
| Measured in the recording | +38.8 kHz at the start, −36.8 kHz at the end |
| Fastest change | −341 Hz/s, at the closest approach |

- A receiver has to find the carrier within **±80 kHz, plus the error of its own oscillator**.
- The symbol rate has the same Doppler in ppm: here from 2 333 413 down to 2 333 310 per second.
- **The symbol clock doesn't follow the carrier.** They were 11.5 ppm apart for the whole pass, so the timing can't be derived from the carrier's offset. It has to be measured by itself.

### Phase

QPSK looks the same after a quarter turn, and nothing in the signal tells the absolute phase. It follows from the decoding:
- A turn of **90°** doesn't decode.
- A turn of **180°** decodes, with every bit inverted. The sync marker then arrives as `E53003E2`.

## The inner code

### Generators and puncturing

The code is the usual one of CCSDS, with G1 = 1111001 (171 octal) and G2 = 1011011 (133 octal). Of the six bits for every three bits of data, four are sent:

| Data bit | C1 (G1) | C2 (G2) |
|---|---|---|
| 1 | **I** of symbol 1 | **Q** of symbol 1 |
| 2 | Not sent | **Q** of symbol 2 |
| 3 | **I** of symbol 2 | Not sent |

CCSDS inverts C2 in the basic rate 1/2 code. Metop doesn't.

### Mapping to I and Q

This is where following the standards leads to a decoder that doesn't work. By the CCSDS documents, the coded bits form one serial stream, C1(1) C2(1) C2(2) C1(3) (C130, table 4-1). Its even bits go to I and its odd bits to Q (C401, 2.4.10). The second symbol would then have C2(2) on I and C1(3) on Q, the reverse of the table above.

All 64 combinations of phase, mirrored spectrum, puncturing position, mapping and inverted C2 were tried on the recording. In the serial order, 5 % of the received bits contradict the decoded data, at best. With C1 on I and C2 on Q, none do, and 29 of 29 sync markers appear. The slides only hint at it: "G1 is associated with the first symbol".

**A mirrored spectrum is a trap.** It has the effect of an inverted C2: the decoder sees no errors at all, but no sync marker ever appears. The falling Doppler shows that the recording is upright.

### Synchronisation

- The puncturing repeats every 2 symbols. With the two phases that is **four cases to try**. The sync marker then tells 0° from 180°.
- A CADU is 5461⅓ symbols long. Only three CADUs together, 16 384 symbols, are a whole number of puncturing periods. Frames can't be found by a fixed pattern of symbols before decoding.
- **The error rate of the inner code is a poor sign of a lock.** Encoding the decoded bits again and comparing them with the received ones gives the rates below. A strong signal in a wrong case has as few errors as a weak one in the right case, so no fixed limit separates them. What works is to compare the four cases with each other, and to trust the sync markers.

| Es/N0 | Right case | Wrong cases |
|---|---|---|
| 4.2 dB, about half of the frames lost | 5.2 % | 7.7 % |
| 6.5 dB | 1.7 % | 7.0 % |
| 11.5 dB | 0.01 % | 5.6 % |
| 16.5 dB, the best of the pass | 0 | 5.1 % |

## The frame

| Bytes | Content |
|---|---|
| 0–3 | Sync marker `1ACFFC1D`, not randomized |
| 4–9 | VCDU header, see below |
| 10–11 | Insert zone: encryption flag and key number, both 0 without encryption |
| 12–13 | M-PDU header: 5 spare bits, and 11 bits with the position of the first packet that begins in this frame |
| 14–895 | 882 bytes of packets, which run on from frame to frame of the same channel |
| 896–1023 | 128 Reed-Solomon check symbols |

The VCDU header, the highest bit first:

| Bits | Field | Value |
|---|---|---|
| 2 | Version | 1 |
| 8 | Spacecraft | 11 = Metop-B, 12 = Metop-A (out of service), 13 = Metop-C |
| 6 | Virtual channel | See [Channels](#channels) |
| 24 | Counter | Counts the frames of its virtual channel, so a gap shows how many were lost |
| 1 + 7 | Replay flag, spare | 0 |

The slides number the satellites as METOP 1 to 3. That 13 is Metop-C was confirmed by its administration message, which says `transmitted-via="Metop-C"`.

### Randomizer

An XOR with x⁸+x⁷+x⁵+x³+1, which starts with all ones at byte 4 of every frame and repeats after 255 bytes. It begins with `FF 48 0E C0 9A 0D 70 BC`. The slides say "OR-ed", which must read XOR.

### Reed-Solomon

| | |
|---|---|
| Code | (255,223), corrects up to 16 bytes per codeword |
| Field | x⁸+x⁷+x²+x+1 |
| Roots of the generator | α^(11·j), j = 112 to 143 |
| Representation of the bytes | **Dual basis.** In the ordinary one, not one codeword fits |
| Interleaving | 4: codeword *i* has the bytes 4+*i*, 8+*i*, 12+*i* and so on, up to byte 1023 |
| Covers | Bytes 4 to 1023, after the randomizer is removed |

A frame is good when all four codewords can be corrected. But that alone doesn't prove that it was sent. Much else is a valid codeword too, mostly without a single error, and turned up in experiments:

| What | Why |
|---|---|
| **Bits that repeat** after 1, 3, 8 or 32, for example | The code is cyclic, so nearly every pattern that repeats often within a codeword is one, and the randomizer, which is removed first, is one itself. No signal at all gives bits that never change, and a strong carrier, because of the puncturing, a pattern of 3 |
| **A frame shifted** by a multiple of 4 bytes, if the bytes that are missing at its end count as erasures | The same reasons |
| **A frame turned by 180°**, with every bit inverted | A codeword whose symbols are all the same is valid, and so is its sum with the frame |
| **Nearly anything**, with about 30 erasures in a codeword | Of 32 check symbols, none are left to contradict it |

So a decoder also has to check the markers at both ends, limit the erasures, and compare the frame with what was received, after coding it again. The version field, the first two bits after the marker, is always `01`, and `10` in a frame that is upside down.

### Channels

The rates come from the counters, over about 650 s of the recording. They are for whole frames, so they include all overhead.

| Channel | Content | Frames per second | kbit/s |
|---|---|---|---|
| 3 | AMSU-A, SEM, HIRS | 0.90 | 7.4 |
| 9 | AVHRR | 88.20 | 722.5 |
| 10 | IASI | 210.80 | 1726.9 |
| 12 | MHS | 0.56 | 4.6 |
| 15 | ASCAT | 5.82 | 47.7 |
| 24 | GOME-2 | 56.65 | 464.1 |
| 27 | A-DCS | 1.06 | 8.7 |
| 29 | GRAS | 3.00 | 24.6 |
| 34 | Housekeeping, administration messages | 0.91 | 7.5 |
| 63 | Fill, about one frame in seven | 59.34 | 486.1 |

Together 427.24 frames per second: no channel is missing.

- **Fill frames** are zero from byte 10 to byte 895, with a valid header and check symbols. The slides say that their counter stands still. It counts like any other.
- When no packet begins in a frame, bytes 12–13 are `FFFF`. The spare bits are then ones, so they have to be masked before comparing the position with 2047.
- Metop-C has no HIRS, but still sends its packets, filled with `FF`.

### Packets

Not needed for CADUs, but their checksums prove a decoder right to the end, independently of Reed-Solomon:

| Channel | Checksum in the last 2 bytes |
|---|---|
| 3, 9, 12, 15, 27 | XOR of all 16-bit words is 0 |
| 10 | CRC-16, polynomial 1021 hex, starting with `FFFF` |
| 24 | The same CRC, but starting with 0 (TD18 mentions this) |
| 29, 34 | None found |

## How strong the signal has to be

Noise was added to the best part of the recording, 254 frames for each line. The decoder in numpy knows the whole piece in advance, so a real receiver with loops will need slightly more.

| Es/N0 | Bits wrong before the inner code | After it | Wrong bytes per codeword | Frames lost |
|---|---|---|---|---|
| 3.8 dB | 6.0 % | 6.9 % | 37 | All |
| 4.0 dB | 5.6 % | 4.4 % | 24 | 94 % |
| 4.2 dB | 5.2 % | 2.7 % | 15 | 46 % |
| 4.5 dB | 4.8 % | 1.6 % | 9 | 5 % |
| **4.7 dB** | 4.3 % | 0.9 % | 5 | **None** |
| 5.1 dB | 3.5 % | 0.26 % | 1.5 | None |
| 6.5 dB | 1.7 % | 0.004 % | 0.03 | None |

- The step from nothing to everything takes less than 1 dB.
- 4.7 dB of Es/N0 are 2.9 dB of Eb/N0 for the 3.5 Mbit/s, or 3.5 dB for the bits before Reed-Solomon.
- Reed-Solomon has nothing left to do above about 7 dB. Its corrections are a good display of the margin below that, and the error rate before the inner code is one up to about 11 dB.

## The recording

A good test for the decoder: it has everything from no reception to a strong signal.

| | |
|---|---|
| Format | 8-bit I and Q, 6 MS/s, 852 s, 10.2 GB |
| Time | 2026-05-09, 09:00:23 to 09:14:35 UTC, by the time stamps in the packets |
| Level | No clipping, no DC offset |
| Es/N0 | Below 3 dB at both ends, up to 16.5 dB in between |
| Decodes | From about 18 s to 827 s, with short fades near the end, such as at 804 s |
| CADUs to expect | About 340 000, or 350 MB. This is an estimate: only pieces of the pass were decoded |

`tests/prototypes/ahrpt/decode.py` decodes any piece of it to CADUs, with exactly the parameters of this document:

```
.venv/bin/python tests/prototypes/ahrpt/decode.py test-recordings/2026-05-09_09-00-24_6000000SPS_1701300000Hz.cs8 --start 289 --seconds 2
```

## SatDump compared

SatDump of 22 October 2026 (commit `9fee079`), pipeline `metop_ahrpt`. It decodes this signal, but not all of its choices should be copied:

| | Specification or recording | SatDump | |
|---|---|---|---|
| Roll-off | 0.6 | 0.5 | **Wrong**, but costs less than 0.01 dB |
| Symbol rate | 2 333 333⅓ | 2 333 333 | Fine |
| Mapping | C1 on I, C2 on Q | The same. A comment says that Metop "swaps symbols" | Right, and agrees with the recording |
| Randomizer, Reed-Solomon | As above | The same | Right |
| Lock of the inner code | [No fixed limit works](#synchronisation) | A fixed limit, which equals 5.6 % | **Weak**: above about 11.5 dB, a wrong case passes too. SatDump works around it with a reset when no frames come |
| Frames that can't be corrected | – | Written to the file like good ones | **Not to be copied** |
| Backup frequency | 1707.0 MHz | Not listed | Missing |

## Mistakes in the published documents

- TD18, table 3: the "total coded data rate" of 2.3 Mbps is the symbol rate. The coded data rate is 4.667 Mbit/s.
- SLD: the randomizer is "OR-ed", and the counter of the fill frames doesn't increment. Neither is true.
- SLD: the band of 1698.75 to 1703.25 MHz isn't centred on the carrier.

## What the CADU file contains

Decided for ImSDR:
1. **Frames are derandomized and corrected**, 1024 bytes each, with the sync marker and the check symbols. By the specification, a CADU is still randomized, but SatDump writes its `.cadu` files like this, and its later stages expect it.
2. **Frames that can't be corrected are left out**, and counted. Their header can't be trusted, and the counters of the channels show the gap.
3. **Fill frames are kept**, 14 % of the file, so that it is the complete stream.

## Sources

| | |
|---|---|
| TD18 | EUMETSAT, [TD 18 Metop Direct Readout AHRPT Technical Description](https://user.eumetsat.int/s3/eup-strapi-media/TD_18_Metop_Direct_Readout_AHRPT_Technical_Description_v3_A_1cb789b653.pdf), EUM/OPS/TEN/08/1663, v3A, July 2021 |
| SLD | EUMETSAT, [METOP Direct Broadcast Satellite to Ground Interface details for HRPT users](https://www.cgms-info.org/wp-content/uploads/2021/10/METOP_Space_comms_Protocols_example.pdf), slides published by CGMS. The physical layer is on page 11 |
| NOAA | NOAA, [CGMS-33 NOAA-WP-19](https://www.cgms-info.org/Agendas/WP/CGMS-33-NOAA-WP-19), a table of Metop's parameters taken from MO-DS-ESA-SY-0048 |
| C130 | CCSDS, [130.1-G-3](https://public.ccsds.org/Pubs/130x1g3e1.pdf), June 2020: the puncturing patterns, the randomizer and the dual basis |
| C131 | CCSDS, [131.0-B-3](https://ecss.nl/wp-content/uploads/2020/04/CCSDS-131.0-B-3_forECSS%28Draft-16Oct2019%29.pdf), September 2017, in the excerpt by ECSS: the convolutional and the Reed-Solomon code |
| C401 | CCSDS, [401.0-B-32](https://public.ccsds.org/Pubs/401x0b32.pdf): conventions for QPSK |
| – | CGMS, [LRPT/AHRPT Global Specification](https://www.cgms-info.org/documents/Direct_Broadcast_Services__LRPT_AHRPT_Global_Specification,_Issue_2_01.pdf), issue 2.0: only the architecture. It leaves the modulation and the coding to each mission |
| – | [SatDump](https://github.com/SatDump/SatDump), for comparison only |
