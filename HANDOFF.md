# Handoff: state of the repo and how to ship the next release

**Last updated:** 2026-09-02, after v0.2.0 shipped.
**Read this first** if you are an agent or a person picking this project up cold.

## Current state: v0.2.0 is DONE and shipped

Nothing is outstanding. The previous handoff (build the Windows sender v0.2.0 and package
its installer) was completed on the Windows machine, smoke-tested, and released.

| Thing | State |
|---|---|
| `main` | `a1bbed4`, pushed, in sync with `origin/main` |
| Tags on remote | `v0.1.0`, `v0.2.0` |
| GitHub Release v0.2.0 | Published, marked Latest, author `sahil-tgs` |
| v0.2.0 assets attached | `AudioSender-Setup-0.2.0.exe`, `phone_receiver-v0.2.0-release.apk` |
| `pc_sender/pubspec.yaml` | `version: 0.2.0` |
| `phone_receiver/pubspec.yaml` | `version: 0.2.0` |

Release page: https://github.com/sahil-tgs/audio-reciver/releases/tag/v0.2.0

v0.2.0 delivered background streaming on both sides: an Android foreground service that
keeps audio playing when the app is backgrounded or the screen is locked, and a Windows
close-to-tray that keeps the sender streaming after you close its window.

**Do not re-do any of that work.** If you were handed an old copy of this file describing
an unbuilt v0.2.0, it is stale.

## Environment gotchas: READ BEFORE YOU COMMIT OR PUSH

These bit us once already and will bite again on a fresh clone.

### 1. Git identity: the global account is the WRONG one

The machine's global git config is a **work** account:

```
user.name  = sahil-m-TE
user.email = sahil.m@turingedge.ai
```

This project must be committed as the personal account **`sahil-tgs` <sahiltgs@gmail.com>**.
It worked previously only because the repo had a **local** config override. A local config
lives in `.git/config` and **does not survive a fresh clone or a deleted directory**.

So immediately after cloning, before any commit:

```bash
git config user.name  "sahil-tgs"
git config user.email "sahiltgs@gmail.com"
git config user.email          # verify it prints the gmail address, NOT @turingedge.ai
```

Every existing commit from `81ee1c1` onward is authored by `sahil-tgs <sahiltgs@gmail.com>`.
Keep it that way.

### 2. The `gh` CLI defaults to the wrong account too

`gh auth status` shows several logins; the **active** one is `sahil-m-TE`, which has no write
access to `sahil-tgs/audio-reciver`. Read commands (`gh release list`) succeed, but any write
fails with a confusing **`HTTP 404: Not Found`** rather than a permission error.

Fix it one of two ways before creating a release:

```bash
gh auth switch -u sahil-tgs           # preferred, persistent
# or, per command, without changing the default account:
GH_TOKEN='<personal-access-token>' gh release create ...
```

Ask the human for the PAT. Do not hardcode one into this repo or any file in it.

### 3. Nothing secret lives in this repo

Audited on 2026-09-02: no `.env`, no keystore (`.jks` / `.keystore`), no `key.properties`,
no certs, no tokens in tracked source. If you are wondering what to back up before wiping a
working copy: **nothing**. All code is pushed and all binaries are on GitHub Releases.

## Known debt to address in a future release

### Android release APK is signed with the DEBUG key

`phone_receiver/android/app/build.gradle` still has:

```
release {
    // TODO: Add your own signing config for the release build.
    signingConfig = signingConfigs.debug
}
```

Consequences, and why this is not a trivial later fix:

- The shipped v0.1.0 and v0.2.0 APKs are debug-signed. The debug keystore lives at
  `~/.android/debug.keystore` on whichever machine built them, is not in the repo, and is
  regenerated per machine. **Building on a different machine yields a different signature.**
- Switching to a proper release keystore changes the signature, so existing users must
  **uninstall before installing** the new APK. Android will refuse the update otherwise.
- Whenever this is done: create the keystore, put its passwords in
  `android/key.properties`, and confirm that file is gitignored. Never commit it. Back the
  keystore up off-machine, because losing it means the same forced-uninstall break again.

Flag the uninstall requirement in the release notes on whichever version makes the switch.

### The Inno Setup script is not in this repo

The Windows installer is built with Inno Setup from a `.iss` script that **only exists on the
Windows machine**. It is not tracked here and cannot be recovered from this repo. Either
commit it on the next Windows build, or recreate it from the recipe in
[BUILDING.md](BUILDING.md) ("Packaging the Windows installer").

## The two-machine split

Development is spread across two machines and neither can do the other's job:

- **Linux / WSL**: writes all Dart and C++ code, builds and signs the Android APK, drives git
  and the GitHub Releases. **Cannot build Windows binaries.**
- **Windows**: the only place `pc_sender` can be compiled and the installer packaged. Needs
  Visual Studio 2022 with the Desktop development with C++ workload, plus Flutter with
  `flutter config --enable-windows-desktop`.

So any change touching `pc_sender/windows/` has to be committed and pushed from Linux, then
pulled and built on Windows. Write a fresh handoff section here when you do that, listing the
files touched and the smoke tests the Linux side could not run.

## Shipping the next release (the workflow that worked for v0.2.0)

1. **Bump versions** in `pc_sender/pubspec.yaml` and `phone_receiver/pubspec.yaml`. Keep them
   in lockstep; the Windows exe stamps its version from pubspec via the `FLUTTER_VERSION`
   CMake defines.
2. **Build the Android receiver** (Linux):
   `cd phone_receiver && flutter build apk --release`
3. **Build the Windows sender** (Windows machine):
   `cd pc_sender && flutter pub get && flutter build windows --release`
   Output lands in `build\windows\x64\runner\Release\`. Package it with Inno Setup.
4. **Stage the binaries** in `releases/`, named `AudioSender-Setup-<ver>.exe` and
   `phone_receiver-v<ver>-release.apk`. `releases/` is **gitignored on purpose**: ship via
   GitHub Releases, never in git history. Do not commit binaries.
5. **Smoke-test on real hardware** before tagging. Both background paths (Android
   foreground service, Windows tray) can only be verified by actually leaving the app and
   confirming audio does not drop.
6. **Commit and push** the source changes. Confirm the identity from gotcha #1 first.
7. **Tag annotated, then push the tag:**
   ```bash
   git tag -a v<ver> <commit> -m "v<ver>: <summary>"
   git push origin refs/tags/v<ver>
   ```
   Annotated, not lightweight, so the tag carries the correct author.
8. **Create the release with assets attached:**
   ```bash
   gh release create v<ver> \
     releases/AudioSender-Setup-<ver>.exe \
     releases/phone_receiver-v<ver>-release.apk \
     --title "v<ver> - <summary>" --notes "..."
   ```
   Mind gotcha #2 or this 404s.
9. **Verify** the assets uploaded and are not truncated:
   ```bash
   gh release view v<ver> --json author,assets \
     -q '.author.login, (.assets[] | "\(.name) \(.size) \(.state)")'
   ```
   Sizes must match the local files byte for byte and `state` must be `uploaded`.

## Housekeeping notes

- Use `-` or a colon in release titles, not the em dash character. The v0.1.0 release title
  has one and it is inconsistent with everything since.
- `git status --porcelain --ignored=matching -uall` is the quick way to confirm the only
  untracked things are regenerable build output (`.dart_tool/`, `build/`, `.gradle/`,
  `.idea/`, generated plugin registrants, the gradle wrapper) plus `releases/`.
- Reference docs: [BUILDING.md](BUILDING.md) for toolchains and build recipes,
  [PROTOCOL.md](PROTOCOL.md) for the wire format, [README.md](README.md) for user-facing
  install and usage.
