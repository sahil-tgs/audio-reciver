# Handoff: build + release PC sender v0.2.0 (close-to-tray background streaming)

**For:** the agent on the Windows machine.
**From:** the Linux/WSL side, which wrote the code but cannot build Windows binaries.
**Goal:** build `pc_sender` v0.2.0, smoke-test the new tray behavior, and produce `AudioSender-Setup-0.2.0.exe`.

## What changed and why

The Windows sender used to quit (and stop streaming) when you closed its window. v0.2.0 makes the close button minimize the app to the system tray and keep streaming in the background, like Discord/WhatsApp/Figma. The WASAPI capture already runs on its own native thread, so keeping the process alive is all that is needed.

Implementation is pure Win32 in the Flutter runner (no new pub packages):

- Intercept `WM_CLOSE` (X button / Alt+F4): hide the window with `SW_HIDE` instead of destroying it.
- Add a tray icon via `Shell_NotifyIcon`, present the whole time the app runs.
- Tray left-click / double-click restores the window; right-click shows a menu with **Open Audio Sender** and **Quit Audio Sender**.
- "Quit" sets a `quitting_` flag and calls `DestroyWindow`, which runs the normal teardown (`AudioSender::Stop()` + `PostQuitMessage`) so the process exits cleanly. Tray icon removed in `OnDestroy`.
- A one-shot balloon ("Still running and streaming in the background...") the first time it hides.

## Files touched (verify your pull contains these)

| File | Change |
|---|---|
| `pc_sender/windows/runner/flutter_window.h` | Tray members + method decls; added `<windows.h>` / `<shellapi.h>` |
| `pc_sender/windows/runner/flutter_window.cpp` | `WM_CLOSE` intercept, tray icon, context menu, quit path |
| `pc_sender/windows/runner/CMakeLists.txt` | Links `shell32.lib` |
| `pc_sender/lib/main.dart` | Footer note about tray behavior |
| `pc_sender/pubspec.yaml` | Version bumped `0.1.0` -> `0.2.0` |
| `README.md` | Documents the tray behavior |

These changes are on branch `main`. Pull latest before building. (The Linux side cannot push; if `git pull` does not show the commit yet, the changes have not been pushed to the remote, so confirm with the human before building.)

## Prerequisites (see BUILDING.md for detail)

- Windows 10 1809+ or Windows 11.
- Visual Studio 2022 with the **Desktop development with C++** workload (MSVC v143 + Windows 10/11 SDK + CMake).
- Flutter on PATH with Windows desktop enabled: `flutter config --enable-windows-desktop`.
- `flutter doctor` should show Windows toolchain green.

## Build steps

```powershell
cd pc_sender
flutter pub get
flutter build windows --release
```

Output: `build\windows\x64\runner\Release\` containing `pc_sender.exe`, `flutter_windows.dll`, the `data\` folder, and any plugin DLLs (shared_preferences). The exe version stamps from pubspec via the `FLUTTER_VERSION` CMake defines, so it should read 0.2.0.

If the build fails, the most likely new-code culprits:
- Linker error on `Shell_NotifyIcon` / `Shell_NotifyIconW` -> confirm the `shell32.lib` line landed in `CMakeLists.txt`.
- `IDI_APP_ICON` undeclared -> confirm `#include "resource.h"` is present in `flutter_window.cpp`.
- `NOTIFYICONDATA` type errors -> the project builds UNICODE, so it should resolve to `NOTIFYICONDATAW`; do not force the `A` variant.

## Smoke test (these are the behaviors the Linux side could NOT verify)

Run the Release exe (start streaming to a phone first so you can confirm audio continuity):

1. Click the window's **X**. Window disappears, a tray icon appears, and the first-time balloon shows. The process stays alive (check Task Manager) and audio on the phone does NOT drop.
2. **Left-click / double-click** the tray icon: window comes back to the foreground with stats still advancing.
3. **Right-click** the tray icon: menu shows "Open Audio Sender" and "Quit Audio Sender". "Open" restores the window. Clicking elsewhere dismisses the menu cleanly.
4. **Quit Audio Sender** from the tray menu: streaming stops, the tray icon disappears, and the process fully exits (no leftover `pc_sender.exe` in Task Manager).
5. Hide/restore a few times while streaming and confirm no audio glitches and the tray icon never duplicates.

## Packaging the installer

The 0.1.0 installer was built with Inno Setup. The `.iss` script is not in the repo, so reuse the one on the Windows machine (bump `AppVersion`/`OutputBaseFilename` to `0.2.0`) or recreate it per BUILDING.md. Bundle the full contents of `build\windows\x64\runner\Release\`.

Target output name: `AudioSender-Setup-0.2.0.exe`.

`releases/` is gitignored on purpose ("ship via GitHub Releases, never in git history"), so do not commit the exe. Stage it locally in `releases/` and attach it to the v0.2.0 GitHub Release.

## Report back

- Build succeeded? Exe version string?
- Result of each of the 5 smoke-test steps (especially #1 audio continuity and #4 clean exit).
- Path/name of the produced installer.
- Any compiler/linker warnings or behavior that differs from the above.
