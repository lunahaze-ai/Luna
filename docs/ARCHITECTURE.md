# Architecture

Luna is one process. Idle, it is a hidden window blocked in `GetMessage`; no
timer, capture device or encoder exists. Recording adds two threads.

```
UI thread            video thread (worker)               audio thread
---------            ---------------------               ------------
tray, hotkeys  --->  ScreenCapture  (DXGI duplication)   AudioSource x 2 (WASAPI)
settings             GPU: scale + RGB->YUV               AudioTimeline  x 2
state shown          VideoEncoder (WMV)                  AutoGain, mix, limiter
     ^               BitrateGovernor                     AudioEncoder (WMA, MP3)
     |                        \                             /
     +---- posted messages     +----> RecordingWriter <----+
                                      (ASF, incremental)
```

| Folder | Responsibility |
|---|---|
| `src/app` | Lifecycle, single instance, window messages, shortcuts |
| `src/tray` | Notification area icon |
| `src/update` | Finds, checks and installs new versions; the network part runs in a short-lived second process |
| `src/ui` | Flyout and menu (`ControlPanel`), floating status, theme, drawing, the status light (`Moon`) |
| `src/recording` | State machine, worker thread, profiles, file naming |
| `src/capture` | Monitor layout, desktop duplication, scaling shader, cursor |
| `src/audio` | WASAPI capture, timeline alignment, mixing |
| `src/encoding` | Windows Media encoders, ASF writer, bitrate governor |
| `src/settings` | `Luna.ini`, startup entry |

## Principles

**One clock.** Every timestamp comes from `QueryPerformanceCounter`, which WASAPI
also reports for captured audio. A recording consists of segments that map system
time to media time. Pausing ends the segment for audio and video at the same
instant, so pauses cannot accumulate an offset.

**Audio has priority.** The audio thread runs at higher priority with one second
of device buffering and never waits for video encoding. `AudioTimeline` places
each packet where it belongs: small clock drift is resampled away (at most
0.2 %), larger jumps become silence of the correct length.

**The UI never blocks.** Commands set atomics and an event. The worker reports
states with `PostMessage`; `RecordingSession::onState` ignores reports that were
overtaken by a stop command.

**Pixels stay on the GPU.** Each monitor is drawn by one shader pass into a
picture-sized target that is already planar YUV. Only 1.5 bytes per *output*
pixel are read back, regardless of the source resolution. Monitors on different
graphics adapters are combined on the CPU at output size.

**Nothing changed, nothing done.** The worker wakes at most at the profile frame
rate and asks for updates without waiting. Windows also reports
redraws that change nothing visible, for example those of Luna's own hidden
capsule, so pictures are compared by `fingerprint()`. An unchanged screen is encoded once
per second, which costs a few hundred bytes and keeps players and the file
writer supplied.

**Always finalize.** Any failure during recording still ends in `save()`. If the
file cannot be finalized, the partial file is kept and named in the notification.

`RecordingWriter` uses Windows' ASF multiplexer and indexer directly. The ready-made
ASF sink collects 64 KB before each write, up to 17 seconds of a still screen that
a crash would lose. Now each 1.5 KB packet goes to Windows when it is full. What a
crash still costs, 3-5 seconds, is waiting in the sound encoder and in the
multiplexer, which spreads large pictures over time.

**The interface is a guest.** `src/ui` draws with GDI+, which is loaded when
something is shown and released afterwards. All windows are excluded from capture
(`keepPrivate`). The flyout and menu are one picture, but below it each control is a real
Windows button or text field, so keyboard and screen readers work. It follows the light, dark and
high-contrast themes and the Windows setting for animations. The interface talks to
the application only through `ui::Host`.

## State machine

```
Idle -> Starting -> Recording <-> Pausing/Paused/Resuming
            |           |                 |
            +-----------+-----------------+--> Stopping -> Finalizing -> Idle
```

A failed start returns to Idle directly. Commands that make no sense in the
current state are ignored.
