# Building audio-reciver from source

The repo ships prebuilt binaries on the [Releases](https://github.com/sahil-tgs/audio-reciver/releases)
page — install those if you just want to use the app. This doc is for
contributors or anyone who wants to build from source.

## Prerequisites

**Both modules:**
- Flutter SDK ≥ 3.24 (`flutter --version`)
- Dart ≥ 3.5 (bundled with Flutter)

**`phone_receiver/` (Android):**
- Android SDK with `platforms;android-34` and `build-tools;33.0.1`
  - Easiest: install [Android Studio](https://developer.android.com/studio),
    let it pull these via the SDK Manager
  - Or CLI: `sdkmanager "platforms;android-34" "build-tools;33.0.1"` after
    accepting licences with `sdkmanager --licenses`

**`pc_sender/` (Windows):**
- Windows 10 version 1809+ or Windows 11
- Visual Studio 2022 with the **Desktop development with C++** workload
  installed — this bundles MSVC v143, the Windows 10/11 SDK, and CMake
- Flutter Windows desktop support enabled (`flutter config --enable-windows-desktop`)

Verify with `flutter doctor`; Android and Windows should both show ✓.

## Building `phone_receiver` (Android)

```bash
cd phone_receiver
flutter pub get
flutter build apk --release   # or --debug
```

Output: `build/app/outputs/flutter-apk/app-release.apk`.

To install directly on a connected phone (USB debugging enabled):

```bash
adb install build/app/outputs/flutter-apk/app-release.apk
```

Or `flutter run` to build, install, and stream logs in one step.

## Building `pc_sender` (Windows)

From **PowerShell** (or any shell that can invoke Flutter on Windows):

```powershell
cd pc_sender
flutter pub get
flutter run -d windows     # dev loop
# or
flutter build windows --release
```

Output (release): `build\windows\x64\runner\Release\pc_sender.exe` plus the
Flutter runtime DLLs next to it.

First build is slow (CMake configure + full MSVC compile of the native
WASAPI capture code). Expect 2–5 minutes. Rebuilds are fast.

### Packaging the Windows installer

The `.exe` alone needs the surrounding DLLs to run. To produce a single-file
installer like the one on the Releases page, the standard approaches are:

- **Inno Setup** — free, simple `.iss` script; what the 0.1.0 installer uses.
- **MSIX** — Flutter has a `msix` package if you want a Microsoft-Store-ready
  bundle.

Either way, include the contents of `build\windows\x64\runner\Release\`
(exe + `flutter_windows.dll` + `data\` folder + any plugin DLLs) in the
installer payload.

## Common issues

### Android

**`Failed to install the following Android SDK packages as some licences have not been accepted.`**
Run `flutter doctor --android-licenses` and accept each (y/y/y/…).

**Gradle daemon OOMs during release build.**
`phone_receiver/android/gradle.properties` sets `-Xmx2G` by default — works
on an 8 GB machine. On smaller boxes, lower further or close other
memory-heavy apps. R8 / ProGuard minification is the memory spike.

### Windows

**`flutter run -d windows` fails with CMake or MSVC errors.**
The "Desktop development with C++" workload isn't installed, or the
Windows 10/11 SDK component is missing. Reopen the Visual Studio Installer
→ Modify → Individual components → tick "Windows 11 SDK (latest)".
Then `flutter clean && flutter run -d windows`.

**Sender says "Windows output must be 48000 Hz".**
Right-click the speaker icon in the tray → Sound settings → your output
device → Advanced → set Default Format to **16-bit, 48000 Hz**. This is a
v1 constraint; the sender doesn't resample.

**Windows Firewall silently blocks UDP.**
On first run, Windows Firewall pops a prompt — tick **Private networks**.
If you missed it: Windows Security → Firewall & network protection → Allow
an app through firewall → find `pc_sender.exe` and check Private.

**`IAudioClient::Initialize` returns `0x88890008 (AUDCLNT_E_UNSUPPORTED_FORMAT)`.**
Almost always the 48 kHz issue above.

## Wire format

Full wire protocol spec: [PROTOCOL.md](PROTOCOL.md). Raw 16-bit LE PCM at
48 kHz stereo, 256-frame (1024-byte payload) UDP packets, 12-byte header.

## Project layout

```
audio-reciver/
├── phone_receiver/          Flutter Android app
│   ├── lib/main.dart              UI + MethodChannel client
│   └── android/app/src/main/kotlin/.../
│       ├── MainActivity.kt        MethodChannel host, controls the service
│       ├── AudioService.kt        mediaPlayback foreground service + wake locks
│       └── AudioReceiver.kt       UDP recv → AudioTrack playback
└── pc_sender/               Flutter Windows app
    ├── lib/main.dart              UI + MethodChannel client
    └── windows/runner/
        ├── audio_sender.{h,cpp}   WASAPI loopback + Winsock UDP
        ├── flutter_window.{h,cpp} Hosts Flutter view + registers MethodChannel
        └── CMakeLists.txt         Links ole32, mmdevapi, avrt, ws2_32
```
