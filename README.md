<img src="docs/logo.png" width="112" alt="Luna's logo: a golden crescent moon and a star">

# Luna

A tiny native Windows screen recorder that lives in the system tray. It records
the screen, the microphone and system audio into a small `.wmv` file, or only the
sound into an `.mp3` file.

![Luna's flyout, menu and floating status in dark and light](docs/preview.png)

1. Download `Luna-<version>.exe` from the [latest release](https://github.com/lunahaze-ai/Luna/releases/latest)
   and run it. It is not code-signed, so Windows may warn before the first start. Luna's logo appears next to the clock.
2. Press **Ctrl+Alt+R** to start recording, and again to stop. Then choose **Save** or **Discard**.
3. Press **Ctrl+Alt+P** to pause and resume.

Until you save them elsewhere, recordings are in `Videos\Luna\Luna_YYYY-MM-DD_HH-mm-ss.wmv`. Click
the icon for a small flyout: start recording, what to record, quality, your recordings and the
settings. Right-click it for a short menu, which also has **Exit Luna**. Both use the colours of
your Windows taskbar and your accent colour. Luna
needs no installation and no administrator rights. It only goes online to look for updates,
which you can turn off.

| Quality | Picture up to | Frames/s up to | Video target | Audio | Good for |
|---|---|---|---|---|---|
| Extreme | 960 x 540 | 10 | 60 kbps | 20 kbps | mostly static content |
| **Compact** (default) | 1280 x 720 | 20 | 160 kbps | 32 kbps | meetings, interviews, tutorials |
| Clear | 1920 x 1080 | 30 | 400 kbps | 48 kbps | smooth motion, small text |

## Recording only sound

Click the icon, then choose **What to record** and **Sound only**. Luna then records the microphone and
the computer's sound without the screen, and a small wave replaces the red dot in the
floating status. Everything else stays the same: shortcuts, pausing, saving, discarding.
Luna remembers the choice until you pick a screen again.

The result is an `.mp3` file, mono, which practically every phone, computer and
transcription service can open.

| Quality | Bitrate | Size per hour |
|---|---|---|
| Extreme | 48 kbps | 21 MB |
| **Compact** (default) | 64 kbps | 28 MB |
| Clear | 96 kbps | 41 MB |

## Save or discard

When you stop, Luna asks whether to keep the recording. The question stays until you
answer it.

- **Save** always opens Windows' save window, where you choose the folder and the name.
  It starts in the folder you used last and asks before replacing a file. Cancelling
  leads back to the question.
- **Discard** removes the recording. **Undo** is offered for eight seconds (longer while
  you point at the message); after that the file moves to the Recycle Bin. If the drive
  has no Recycle Bin, Windows asks before deleting it.

Both are also in Luna's flyout and menu, for the keyboard and screen readers. **Show** in the message
after saving opens the folder with the file selected.

Nothing is lost if you do not answer: from the moment you stop, the recording is a complete
file in the default folder (see the settings). It stays there if you start the next recording,
exit Luna or shut down.

## Is it recording?

While Luna records, a small label at the edge of the recorded screen shows a red
dot and the time. The dot swells with the sound being recorded. Two amber bars mean
paused. The icon next to the clock is the plain logo when ready. Otherwise
it has a badge in its corner: red with a dot while recording, amber with two bars when
paused, blue with an arrow while saving, orange with an exclamation mark after a problem.

- Point at the label to pause or stop.
- Drag it to any corner, or to the middle of the top or bottom edge.
- Double-click it for the flyout, right-click it for the menu. During a recording the
  flyout shows whether your microphone and the computer's sound arrive.
- It can be turned off in the settings.

The label, the flyout, the menu and Luna's messages are only for you: Windows leaves them
out of recordings, screenshots and screen sharing. This needs Windows 10 version
2004 or later. Older versions cannot hide windows, so there the label stays away
and messages appear as Windows notifications.

The icon next to the clock and its tooltip belong to the taskbar and do appear in a
full-screen share.

## Good to know

- Luna always records the Windows **default** microphone and playback device, and
  follows them when they change. A notification appears if one is missing.
- If another program already uses a shortcut, Luna says so when you start it. The
  flyout and the floating status keep working.
- While a recording is running its file is called `*.recording.wmv`. If Luna or
  Windows crashes, that file remains and is playable except for about the last
  5 seconds, but has no seek index. A sound-only recording (`*.recording.mp3`) loses
  less than a second and needs no repair.
- When the disk is nearly full (under 50 MB free), Luna stops and saves.
- When the computer sleeps, the recording pauses and continues after wake-up.
- Settings are stored in `Luna.ini` next to the app, or in
  `%LOCALAPPDATA%\Luna` if that folder is read-only.
- To update by hand, exit Luna, put the new file in the same folder and open it. It keeps
  your settings and takes over **Start with Windows**. The old file can then be deleted.
- Windows N editions need the Media Feature Pack from Microsoft.

## Updates

From version 1.9, Luna keeps itself up to date. Shortly after it starts, and then every
twelve hours, it asks GitHub for the number of the latest release. If that is newer, it
downloads the file, checks it and switches over once the PC has not been touched for a
minute: never during a recording or while a recording waits to be saved. Nothing appears on
the screen; the settings show the version you have. Settings, shortcuts and **Start with
Windows** carry over.

- Every update is signed, and Luna installs only files whose signature matches the key
  built into it. An older version is never installed over a newer one.
- Nothing about you or your recordings is sent. As with any download, GitHub sees your
  internet address.
- Turn it off in the settings under **Update automatically**; Luna then never goes online.
- If Luna's folder is read-only for you, update by hand.
- If you moved Luna's icon out of the hidden icons, Windows may put it back after an
  update, because it treats the new file as a new app.

## Building

Requirements: Visual Studio 2022 or later (or its Build Tools) with the C++ x64
tools and a Windows 10/11 SDK. There are no third-party dependencies.

With only the Visual Studio tools:

```powershell
scripts\build.ps1                      # dist\Luna-<version>.exe
scripts\build.ps1 -Config Dev -Tests   # build\Dev, with diagnostics and test tools
```

A release consists of `Luna-<version>.exe` and `Luna-<version>.exe.sig`. The second file is
made with `scripts\sign.ps1 dist\Luna-<version>.exe`, which needs the private key. A build
with an empty `src/update/PublicKey.h` does not update itself.

With CMake and Ninja, from an *x64 Native Tools* prompt:

```powershell
cmake --preset release
cmake --build --preset release         # dist\Luna-<version>.exe
```

Debug symbols (`Luna.pdb`) stay in the build folder. The icons
are made from `resources/logo.png` by `tools/MakeIcons.cpp`; `scripts\build.ps1 -Icons`
redraws them. The artwork is only scaled, never redrawn.

## Testing

`LunaTest` drives the real app and decodes the files it produces. Use a
copy of it, named `Luna.exe` here, in its own folder, with a `Luna.ini` whose `OutputDirectory`
points to a scratch folder. These tests record your actual screen and microphone.

```powershell
LunaTest unit [D:\other\drive\]               # layout, bitrate, audio timeline and file writing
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
