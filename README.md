# Luna

A tiny native Windows screen recorder that lives in the system tray. It records
the screen, the microphone and system audio into a small `.wmv` file, or only the
sound into an `.mp3` file.

![Luna's bar, menu and floating status](docs/preview.png)

1. Download [`Luna.exe`](https://github.com/lunahaze-ai/Luna/releases/latest/download/Luna.exe)
   and run it. It is not code-signed, so Windows may warn before the first start. A crescent moon appears next to the clock.
2. Press **Ctrl+Alt+R** to start recording, and again to stop and save.
3. Press **Ctrl+Alt+P** to pause and resume.

Recordings are saved to `Videos\Luna\Luna_YYYY-MM-DD_HH-mm-ss.wmv`. Click
the moon for a small bar with the record button. Right-click it, or press the three
dots in the bar, for the menu: what to record, quality, recordings, settings and exit. Luna
needs no installation, no administrator rights and no network connection.

| Quality | Picture up to | Frames/s up to | Video target | Audio | Good for |
|---|---|---|---|---|---|
| Extreme | 960 x 540 | 10 | 60 kbps | 20 kbps | mostly static content |
| **Compact** (default) | 1280 x 720 | 20 | 160 kbps | 32 kbps | meetings, interviews, tutorials |
| Clear | 1920 x 1080 | 30 | 400 kbps | 48 kbps | smooth motion, small text |

## Recording only sound

Choose **Record**, then **Sound only** in the menu. Luna then records the microphone and
the computer's sound without the screen, and a small wave replaces the red dot in the bar
and the capsule. Everything else stays the same: shortcuts, pausing, naming, discarding.
Luna remembers the choice until you pick a screen again.

The result is an `.mp3` file, mono, which practically every phone, computer and
transcription service can open.

| Quality | Bitrate | Size per hour |
|---|---|---|
| Extreme | 48 kbps | 21 MB |
| **Compact** (default) | 64 kbps | 28 MB |
| Clear | 96 kbps | 41 MB |

## Naming a recording

When a recording is saved, choose **Rename** in the message, type a name and press
Enter. Later, **Rename** in the menu does the same for the last recording until
Luna is closed. Characters Windows does not allow are replaced or left out, and
another file is never overwritten. Clicking elsewhere keeps what you typed; Esc
leaves the name as it was.

**Discard**, next to Save, removes the recording. **Undo** is offered for eight
seconds (longer while you point at the message); after that the file moves to the
Recycle Bin. If the drive has no Recycle Bin, Windows asks before deleting it.

## Is it recording?

While Luna records, a small capsule at the edge of the recorded screen shows a red
dot and the time. Its rim glows with the sound being recorded. Two amber bars mean
paused. The moon next to the clock changes colour too: lavender when ready, coral
while recording, amber when paused, blue while saving, orange after a problem.

- Point at the capsule to pause or stop.
- Drag it to any corner, or to the middle of the top or bottom edge.
- Double-click it for the bar, right-click it for the menu. During a recording the
  menu shows whether your microphone and the computer's sound arrive.
- It can be turned off in the settings.

The capsule, the bar, the menu and Luna's messages are only for you: Windows leaves them
out of recordings, screenshots and screen sharing. This needs Windows 10 version
2004 or later. Older versions cannot hide windows, so there the capsule stays away
and messages appear as Windows notifications.

The moon next to the clock and its tooltip belong to the taskbar and do appear in a
full-screen share.

## Good to know

- Luna always records the Windows **default** microphone and playback device, and
  follows them when they change. A notification appears if one is missing.
- If another program already uses a shortcut, Luna says so when you start it. The
  bar and the capsule keep working.
- While a recording is running its file is called `*.recording.wmv`. If Luna or
  Windows crashes, that file remains and is playable except for about the last
  5 seconds, but has no seek index. A sound-only recording (`*.recording.mp3`) loses
  less than a second and needs no repair.
- When the disk is nearly full (under 50 MB free), Luna stops and saves.
- When the computer sleeps, the recording pauses and continues after wake-up.
- Settings are stored in `Luna.ini` next to `Luna.exe`, or in
  `%LOCALAPPDATA%\Luna` if that folder is read-only.
- Windows N editions need the Media Feature Pack from Microsoft.

## Building

Requirements: Visual Studio 2022 or later (or its Build Tools) with the C++ x64
tools and a Windows 10/11 SDK. There are no third-party dependencies.

With only the Visual Studio tools:

```powershell
scripts\build.ps1                      # dist\Luna.exe
scripts\build.ps1 -Config Dev -Tests   # build\Dev, with diagnostics and test tools
```

With CMake and Ninja, from an *x64 Native Tools* prompt:

```powershell
cmake --preset release
cmake --build --preset release         # dist\Luna.exe
```

Debug symbols (`Luna.pdb`) stay in the build folder. The icons are drawn
by the same code as the interface (`src/ui/Moon.cpp`);
`scripts\build.ps1 -Icons` redraws them.

## Testing

`LunaTest` drives the real `Luna.exe` and decodes the files it produces. Use a
copy of `Luna.exe` in its own folder, with a `Luna.ini` whose `OutputDirectory`
points to a scratch folder. These tests record your actual screen and microphone.

```powershell
LunaTest unit                                  # layout, bitrate, audio timeline and file writing
LunaTest audio                                 # levels of every microphone; stores nothing
LunaTest record C:\t\Luna.exe C:\t\rec 60 2    # 60 s with 2 pauses: RAM, CPU, file checks
LunaTest robust C:\t\Luna.exe C:\t             # crash, shutdown, sleep, bad folder, key mashing
LunaTest cycles C:\t\Luna.exe C:\t\rec 100     # start/stop leak check
LunaTest show sync 40 0 0 1920 1080            # flash + beep window; record it, then:
LunaTest sync C:\t\rec\Luna_....wmv            # audio/video offset
EncodeBench out.wmv typing Compact 600         # offline size benchmark for one workload
```

With `SoundOnly=1` in that `Luna.ini`, `record`, `robust` and `cycles` test sound-only
recordings.

For long-duration checks run `LunaTest record ... 3600` (or 28800) and compare
the memory, handle and thread counts it prints.

## Documentation

- [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md): how the pieces fit together
- [docs/ENCODING.md](docs/ENCODING.md): why this codec and rate control
- [docs/PERFORMANCE.md](docs/PERFORMANCE.md): measurements and limitations

## License

[MIT](LICENSE)
