# SoundCloudApp

A native SoundCloud desktop app for Windows *(Linux support may come later)* — written in **C++20**.

---

## About

**SoundCloudApp** is built for people who don't want to keep a heavy web browser open just to listen to music. Instead of wrapping a web view in Electron/Chromium, it runs completely natively in C++ with low RAM usage, fast startup, high stability, and a clean, straightforward interface.

---

## Screenshots

![Browse View](screenshots/browse.jpg)
![Player & Visualizer](screenshots/player.jpg)
![Artist Profile](screenshots/artist.jpg)

---

## Features

- **Native C++20 & Hardware-Rendered UI**: Built with Win32, WGL OpenGL 2, Dear ImGui (with FreeType font rasterization), and an LRU OpenGL texture cache for smooth scrolling and minimal memory usage.
- **In-Memory Audio Streaming**: Decodes HLS (`.m4s` / `fMP4`) and progressive audio streams directly in RAM using FFmpeg (`libavformat`, `libavcodec`, `libswresample`) and plays via `miniaudio` without writing temporary stream files to disk.
- **Windows Integration (SMTC)**: Integrates with Windows System Media Transport Controls — shows the active track, artist, and cover art in the Windows media flyout and responds to `Fn` / headset media keys (Play, Pause, Next, Previous, Stop).
- **Discord Rich Presence**: Connects directly over Discord's Named Pipe IPC (`Listening` Type 2) to display the current track, cover art, clickable SoundCloud link, and a live progress bar.
- **Offline Playback (`.sctrk`)**: Optionally saves liked songs (audio + cover art + metadata) into a custom `.sctrk` binary package so saved tracks play directly from your PC even without an internet connection.
- **Browse, Artist Profiles & Player View**: Includes SoundCloud-style track cards, clickable artist profile tabs (banner, tracks, albums, playlists, likes), a spectrum seek bar, and an immersive Player tab with a real-time audio visualizer.

---

## Requirements & Building

### Prerequisites
- **Windows 10 / 11 (x64)**
- **Visual Studio 2022** (*Desktop development with C++*, MSVC v143, C++20, Windows 10/11 SDK)
- **[vcpkg](https://github.com/microsoft/vcpkg)**

### Dependencies (`vcpkg.json` — `x64-windows-static`)
- `imgui` (`win32-binding`, `opengl2-binding`, `freetype`)
- `curl` (`schannel`)
- `ffmpeg` (`avcodec`, `avformat`, `swresample`)
- `miniaudio`
- `nlohmann-json`
- `stb`

### Build Steps
1. Clone and bootstrap `vcpkg` (skip if already installed):
   ```powershell
   git clone https://github.com/microsoft/vcpkg.git %USERPROFILE%\vcpkg
   %USERPROFILE%\vcpkg\bootstrap-vcpkg.bat
   %USERPROFILE%\vcpkg\vcpkg.exe integrate install
   ```

2. Install all static dependencies from `vcpkg.json`:
   ```powershell
   cd SoundCloudApp
   %USERPROFILE%\vcpkg\vcpkg.exe install --triplet x64-windows-static
   ```

3. Open `SoundCloudApp.sln` in Visual Studio 2022, select **Release | x64** (or **Debug | x64**), and build.

---

## License

This project is licensed under the **GNU General Public License v3.0 (GPL-3.0)** — see the [LICENSE](LICENSE) file for details.
