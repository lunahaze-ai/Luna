# Encoding decisions

Luna uses only encoders that ship with Windows. The container is ASF (`.wmv`),
which is written incrementally: a killed recording stays playable without any
repair step.

Sound-only recordings are plain `.mp3` files from Windows' own MP3 encoder (the "ACM
Wrapper MFT"). MP3 opens on nearly every device, and a file is just a row of frames
that can each be played alone: no header to complete and no index to write, so a killed
recording is already a finished file. The bitrate is constant, which gives players the
right duration and exact seeking. The encoder does not report how large its output can
be, and returns nothing, without an error, if the buffer is too small.

AAC in `.m4a` would sound better at the same size, but its index is written at the
end, so a crash would lose the whole recording.

## Video codec: Windows Media Video 7 (`WMV1`)

All four Windows Media screen/video encoders were tried at 1280 x 720 with the
same content on the development machine:

| Encoder | Encoder memory | Result |
|---|---|---|
| MSS2 (WMV9 Screen) | - | Rejected. In a talking-head test it kept 14 of 300 frames at 80 kbps; it needed about 1.6 Mbps for motion, and it stalled on static content around the 30 s key frame. |
| WMV3 (WMV9) | about 42 MB, 66 MB with default settings | Rejected. Together with capture and audio it would break the 50 MB limit. Decoded pictures also came back with a washed-out range. |
| WVC1 (VC-1) | about 43 MB | Rejected for the same memory reason. |
| **WMV1** | **about 22 MB** | Used. Lowest memory, about 7-10 ms CPU per 720p frame, and enough quality at the settings below. |

The price of WMV1 is weaker compression of motion. `MFPKEY_COMPLEXITYEX` is 0, its
fastest setting: 40 % less CPU for 2-6 % larger files at the same picture quality.

## Rate control: constant quality plus `BitrateGovernor`

At a constant *bitrate*, WMV1 made static text blurry and left ghosts of earlier
windows. Luna therefore encodes every frame at constant quality (85) and
controls the *number* of frames:

- Unchanged pictures are skipped, except for one tiny frame per second.
- `BitrateGovernor` saves up unused bits (at most 5 minutes' worth). Page flips
  spend from that reserve and stay instant.
- When most of the reserve is spent and motion goes on, `DetailPolicy` switches from
  quality 85 to 40. Moving text can still be read, and frames are about a third of
  the size. Half a second after the screen settles, pictures are sharp again. The
  encoder cannot change its quality while running, so it is restarted, which takes
  about 10 ms. WMV1 frames carry all their parameters, so players do not notice.
- If that is not enough, the frame rate drops, but not below 8 frames per second.
  Up to version 1.4 it could drop to one frame per 3 seconds, which looked frozen.

The profile's bitrate is therefore a long-term goal, not a cap. Non-stop
full-screen motion exceeds it (see [PERFORMANCE.md](PERFORMANCE.md)).

## Key frames

Key frames are sent every 60 seconds, which is also the seek granularity in the
worst case. WMV1 also leaves faint residue when a completely new page is coded as
a delta frame. `KeyFramePolicy` detects this: after large delta frames, the first
quiet moment triggers one extra key frame. Five seconds after a page change,
measured against the source picture:

| Workload | Without | With | Cost |
|---|---|---|---|
| Code editor, new file | 30.2 dB, dim text broken up | 32.7 dB, clean | +6 MB/h with a new file every 30 s |
| Document, new page | 27.5 dB, visible specks | 31.1 dB, clean | about 0 |

A caret or a webcam tile does not trigger it, and continuous scrolling does not
either.

## Colour conversion

The encoders accept RGB, but that path added 6-8 MB for internal conversion. Luna
converts to planar YUV in its scaling shader instead.

## Audio codec: WMA, mono, 44.1 kHz

The nearest mono modes the encoder offers are 20, 32 and 48 kbps; there is no
24 kbps mode, so Extreme uses 20. Audio is about 9, 14 and 21 MB per hour, which
is most of the file when the screen is quiet.

## Container details

- The ASF writer silently drops packets that exceed the declared bitrate. Luna
  sets `MFPKEY_ASFMEDIASINK_AUTOADJUST_BITRATE` so that page flips survive.
- Finalizing adds the duration and the seek index, and takes about 0.1 s.
