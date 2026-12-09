# LAN Phone Camera Driver (Windows virtual webcam)

A Windows virtual webcam named **"LAN Phone Camera"**. It lets any Windows application use a phone camera that is streamed over the local network by [lan-camera-streaming](https://github.com/WRDeadman10/lan-camera-streaming) (which mounts this repository as its `vcam/` submodule).

This repository is only the Windows side: two camera implementations, a setup tool and an installer. It does not capture, encode or store video.

## How it works

1. Install once with the installer (`lan-camera-setupv<version>.exe`, one UAC prompt).
2. On the PC, open the viewer page of the streaming server and join the room the phone is streaming to.
3. Click **Set as Webcam**. The browser opens a `lancam://stream?...` link and `lancam-setup.exe` saves the room, PIN and server address (no UAC).
4. Choose **LAN Phone Camera** in Windows Camera, Teams, Zoom, Chrome, OBS, Unity, ffmpeg and similar apps.

The cameras read the server's MJPEG stream (`/stream/<room>?pin=<pin>`) with WinHTTP, decode frames with the Windows Imaging Component, and output **1280x720 at 30 FPS**, letterboxed whatever size or orientation the phone sends.

## Components

| File | Output | Role |
|---|---|---|
| `src/lancam_mfsource.cpp` | `LanCamMfSource.dll` | Media Foundation virtual camera (Windows 11): Windows Camera, Teams, Zoom, Chrome, Unity |
| `src/lancam_filter.cpp`, `src/dll_main.cpp` | `LanCamFilter.dll` | DirectShow source filter: OBS, ffmpeg, Chrome/Electron, older software |
| `include/mjpeg_decoder.h` | header | MJPEG-over-HTTP client with WIC decode and automatic reconnect |
| `include/config_manager.h` | header | Room, PIN and host session files |
| `src/lancam_setup.cpp` | `lancam-setup.exe` | Install, uninstall and `lancam://` protocol handler |
| `installer/lan-camera.iss` | installer | Inno Setup 6 wizard |

## Design goals

- Works as a normal camera in both the Media Foundation and DirectShow stacks.
- User-mode only: no kernel driver and no test-signing.
- One-file install, an entry in "Installed apps", a clean uninstall, no Visual C++ redistributable (static runtime), logs for failures.

## Requirements and limits

- Windows 11 for the Media Foundation camera (the API does not exist on Windows 10). The DirectShow camera also works on Windows 10.
- The installer and DLLs are currently unsigned.
- A clean-machine install test is still outstanding (verified on one development PC).

## Build

C++17, MSVC (Visual Studio 2022, x64) and Inno Setup 6:

```bat
build.bat
```

The installer is written to `build/installer`. Standalone builds use version `1.0.0` unless `LANCAM_VERSION` is set.

## Documentation

See `docs/`: [project overview](docs/project-overview.md), [architecture](docs/architecture.md), [decisions](docs/decisions.md), [roadmap](docs/roadmap.md), [tasks](docs/tasks.md) and [AI hand-off](docs/ai_handoff.md).
