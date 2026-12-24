# Performance

Measured on 22 December 2026 with the Release build on one computer: Core
i5-12400 (12 threads), Intel UHD 730, 16 GB, Windows 11 build 26300, two
1920 x 1080 monitors. "Private WS" is the private working set (Task Manager's
"Memory" column). Luna never trims its working set. Other hardware will differ.

## Targets

| | Target (stretch) | Measured | |
|---|---|---|---|
| `Luna.exe` | 2 MB (1 MB) | 520,704 bytes (0.50 MB) | met |
| Startup until the tray icon exists | 200 ms (100) | 37-116 ms | met |
| Idle, before the first recording | 5 MB (2) | 1.4-1.9 MB; 2.1 MB after using the menu | met |
| Idle, **after** a recording | 5 MB (2) | 8-13 MB; up to about 18 MB after 100 or more | **missed** |
| Idle CPU | about 0 | 0.000 s in 2 s | met |
| Start until the file is open | 500 ms (200) | 58-278 ms; once 2.1 s in about ten starts, cause unknown | mostly met |
| Recording memory, Extreme | 50 MB (30) | 31 MB peak | met |
| Recording memory, Compact | 50 MB (30) | 41-42 MB peak; 45 MB for two monitors at 1920 x 540 (Clear) | met |
| Recording memory, Clear at 1080p | 50 MB (30) | **72 MB** peak | **missed** |
| Recording CPU, share of the machine | 3 % (1 %) | Compact up to 0.9 %; Clear about 3.4 % during constant motion | **missed by Clear in constant motion** |
| Compact, low-motion screen | 50 MB/h (30) | 17-34 MB/h | met |

**Memory after a recording.** About 6 MB is held by the graphics driver, which
stays loaded in the process. Unloading Direct3D, compacting the heap and freeing
unused COM libraries won back less than 0.5 MB, so Luna does not try. Restarting
Luna returns it to 1.4 MB.

**Clear.** The Windows encoder itself needs about 50 MB at 1080p. Compact stays
below the limit.

## Smoothness, version 1.5 (11 s live, moving 640 x 360 window)

| Profile | Frames per second, 1.4.1 | 1.5 | Largest gap | CPU average, 1.4.1 | 1.5 | Peak private WS |
|---|---|---|---|---|---|---|
| Compact | 5.1 | 20.1 | 0.05 s | 0.46 % | 0.85 % | 41.9 MB |
| Clear | 10.0 | 26.2 | 0.07 s | 1.51 % | **3.35 %** | 73.1 MB |

Continuous scrolling on Clear: 18 frames in 40 s before, 17 per second now. Clear
exceeds the 3 % CPU target while large parts of the screen move without pause. Sound
and picture are 14 ms apart on average (-9 to 38 ms, 6 pairs, one pause).

## Sound only, version 1.6 (Compact)

| | Measured |
|---|---|
| Recording memory | 4.1 MB peak private WS |
| Recording CPU | 0.04 % of the machine on average, 0.26 % peak |
| Idle after a recording | 2.6 MB; 3.3 MB after 60 recordings |
| Size | 27.5 MB per hour, whatever the content |
| First sound in the file | 3.0 s in the file for 3 s between the commands, 6 of 6, also right after launch |
| Process killed after 25 s | 24.5 s playable, right duration, seeking works |
| Start/stop cycles | 60 of 60 files, no handle growth |
| Unicode folder, shutdown, sleep, second instance, key mashing | passed, all files readable |
| Stopped before the sound began | no file, and a message that nothing was recorded |

## Live recordings, version 1.0 (20 s each, synthetic content on a 1080p monitor)

| Profile, content | Peak private WS | CPU average / peak |
|---|---|---|
| Compact, static | 41.3 MB | 0.31 % / 1.8 % |
| Compact, code | 41.4 MB | 0.44 % / 2.1 % |
| Compact, typing | 41.3 MB | 0.25 % / 1.8 % |
| Compact, non-stop scrolling | 41.8 MB | 0.09 % / 1.0 % |
| Compact, meeting | 41.3 MB | 0.39 % / 2.1 % |
| Extreme, typing | 31.2 MB | 0.20 % / 1.0 % |
| Clear, typing | 72.4 MB | 1.55 % / 3.1 % |

GPU use was about 2.5 % with about 20 MB of shared graphics memory. These runs
were made before the last three fixes (key-frame refresh, writer shutdown, frame
time after a pause); the 10-minute run below used the final code.

## File size, MB per hour

From `EncodeBench`: Luna's encoder, bitrate governor and file writer fed with
synthetic content, 3-4 minutes per cell and extrapolated. Every frame was decoded
again. Audio is included.

| Content | Extreme | Compact | Clear |
|---|---|---|---|
| Static screen | 11 | 17 | 28 |
| Slides (new one every 25 s) | 13 | 19 | 32 |
| Typing | 15 | 25 | 44 |
| Code (new page every 30 s) | 19 | 29 | 56 |
| Document (new page every 45 s) | 21 | 32 | 63 |
| Full-screen talking head | 35 | 87 | 239 |
| Meeting | 50 | 110 | 308 |
| Mixed | 54 | 134 | 386 |
| Non-stop full-screen scrolling | 226 | 536 | 2,097 |

The talking head and meeting are drawn animations. Real camera pictures contain
noise and will probably be larger.

## Reliability

| Test | Result |
|---|---|
| Live recording, 10 minutes, Compact, one pause | passed: 600.9 s, 2,989 frames, largest frame gap 0.41 s, 41.7 MB peak, CPU 0.44 % average, 37 MB/h, audio and picture end together |
| Start/stop cycles | 250 of 250 files saved; memory levels off at 17-19 MB after about 60 cycles (11.6 to 17 MB private WS) |
| 8 hours of content through encoder, writer and decoder, faster than real time | 28,800 of 28,800 frames decoded, duration 28,800.03 s, 254 MB file, encoder memory unchanged (+24.5 MB) |
| Audio/picture offset with two pauses | picture later by 59 ms on average (29-85 ms), 6 of 6 pairs |
| Audio clock drift, simulated for 10 minutes | at most 1.5 ms, no gaps |
| Unicode folder; missing folder; exit, shutdown and stop-while-paused during recording; simulated sleep; second instance; random key mashing | passed, all files readable |
| Process killed after 25 s, version 1.4.1 | playable for the first 20.5-22.3 s in 7 of 7 runs, no duration or seek index. Version 1.4 kept 8-22 s |
| One stream 3, 8 or 20 s behind the other | complete file |
| 3 hours of content through encoders and writer, version 1.4.1 | 10,800 of 10,800 frames, same file size and structure as Windows' own ASF sink, seeking works |
| Floating status: cost for the recording, version 1.3 (Compact, 14 s runs, alternating) | with: 42.3 MB peak, 0.31-0.35 % CPU, 47-50 frames; without: 41.5 MB, 0.32-0.37 %, 49-50 frames |
| Discarding, version 1.4 | Undo keeps the file; otherwise it is in the Recycle Bin after about 9 s, or at once when Luna exits; a file open elsewhere is kept, with a message. The question for drives without a Recycle Bin was not tested |
| Start/stop cycles, version 1.3 | 100 of 100 files saved |
| Save or discard, version 1.7, through the real Windows save window | 21 of 21 checks: the question stays; cancelling returns to it; new name, other drive, replacing after a warning; target in use loses nothing; Undo; recording while the window is open; exit with the window open; MP3 |
| Automatic update, version 1.9, against a local server | 20 of 20 checks: changed file, wrong key, missing signature, older version and odd version numbers refused; swap while running; waits for recording and question; shortcut, settings and startup entry kept; off means no contact. Since 1.9.2 nothing is shown |
| Flyout and menu, version 1.8 | 25 of 25 checks by mouse messages and keyboard: every page, choice, start, pause, stop, save, discard, exit; dark, light and high contrast looked at |
| Floating status, bar and menu, version 1.3 | Windows confirms all as excluded from capture (version 1.1 was also checked with a screenshot) |
| Status label of version 1.0, same mechanism | present in a GDI screenshot, Windows Graphics Capture and Luna's own file with the exclusion turned off; absent from all three in the normal build |

## Not tested

- The floating status and menu inside actual Teams, Zoom or Meet sessions, and on Windows 10.
- **Real-time recordings longer than 10 minutes.** The 8-hour result above does
  not cover screen capture or audio devices. For a full check, run
  `LunaTest record ... 28800`.
- Windows 10, other graphics cards, ARM, computers with two GPUs.
- Plugging and unplugging monitors or audio devices, and Bluetooth headsets.
- Real sleep, a real Explorer restart, a really full disk. The first two were
  simulated with the window messages Windows sends.
- The menu with a screen reader. It uses standard Windows buttons with full names.
- Portrait and mixed-DPI monitors (only the layout calculation is unit-tested).
- Speech into a real microphone: the default microphone here was near silent
  during the tests, so only capture without gaps was confirmed.
- Real meetings with a webcam, and speech quality judged by a listener.
- Building with CMake; the released file was built with `scripts/build.ps1`.

## Known limitations

- Two side-by-side 1080p monitors share 1280 x 360 in Compact, which makes small
  text hard to read. Record one monitor, or use Clear (1920 x 540).
- During non-stop motion the frame rate falls to one frame per 3 seconds to
  protect file size and sharpness, and the file still exceeds the bitrate target.
- The microphone and system audio are one mono track and cannot be separated.
- Extreme uses 20 kbps audio, because Windows has no 24 kbps mono mode.
- Windows or the graphics driver keeps one event handle (a few bytes) per
  recording until Luna exits.
- Protected video (DRM) appears black.
