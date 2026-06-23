# audio-reciver

Turn your phone into a Wi-Fi audio sink for your PC. Plug wired earphones
into your phone, walk around the house, and keep hearing whatever is
playing on the PC. The wire stays on the phone; the phone bridges to the
PC over your Wi-Fi.

Two modules: a **Windows sender** that captures system audio via WASAPI
loopback and streams raw PCM over UDP, and an **Android receiver** that
plays it back through `AudioTrack`.

```
  ┌──────────────────┐                   ┌────────────────────┐
  │   Windows PC     │  48 kHz / stereo  │   Android phone    │
  │                  │   PCM over UDP    │                    │
  │ WASAPI loopback  ├──────────────────▶│ UDP listener       │
  │ Flutter UI       │     port 5005     │ AudioTrack         │
  │                  │                   │ wired earphones    │
  └──────────────────┘                   └────────────────────┘
```

## Install

Grab the prebuilt binaries from the [Releases page](https://github.com/sahil-tgs/audio-reciver/releases):

| File | Platform | Size |
|---|---|---|
| `AudioSender-Setup-X.Y.Z.exe` | Windows 10/11 | ~11 MB |
| `phone_receiver-vX.Y.Z-release.apk` | Android | ~20 MB |

Android: enable "Install from unknown sources" for your file manager, tap
the APK. Windows: run the installer; accept the Windows Firewall prompt
on first launch (private networks).

To build from source instead, see [BUILDING.md](BUILDING.md).

## Usage

1. **Phone:** open the app, note the IP shown under "This device IPs" (the
   `wlan0` row), tap **Start listening**.
2. **PC:** open the app, enter the phone's IP, keep port `5005`, press
   **Start streaming**.
3. Plug earphones into the phone, turn the media volume up, play something
   on the PC. Audio lands on the phone within ~1 second.

Both devices must be on the same Wi-Fi network.

## Requirements

- Windows 10 (1809+) or Windows 11 on the PC.
- Android 7.0 (API 24) or newer on the phone.
- Windows audio output set to **48 kHz** (Sound settings → device
  properties → Advanced → Default Format → 16-bit, 48 000 Hz). The sender
  refuses to start at other rates in v1; see
  [#known-limits](#known-limits-of-v1) below.
- Both devices on the same Wi-Fi; 5 GHz strongly recommended for reliable
  playback.

## How it works

- **Capture.** The Windows app uses **WASAPI loopback** on the default
  render endpoint to tap the system audio mix at 48 kHz, converts
  float32/int16 samples to 16-bit LE PCM, and packs them into 256-frame
  (1024-byte) payloads with a 12-byte header. Closing the window minimizes
  the sender to the system tray and keeps streaming; right-click the tray
  icon for **Quit**.
- **Transport.** Raw UDP to the phone's IP. No ACKs, no retries — losses
  show up as a tick in the sender stats and the receiver just plays
  whatever arrives. ~187 packets/sec, ~1.6 Mbit/s.
- **Playback.** The Android app listens on a `DatagramSocket`, validates
  the `ARCV` magic, and writes the PCM directly into a `MODE_STREAM`
  `AudioTrack` (low-latency performance mode when the OS supports it).
  A ~60 ms jitter buffer smooths Wi-Fi hiccups.
- **Background.** The receiver runs inside a `mediaPlayback` foreground
  service holding a Wi-Fi lock and a partial CPU wake lock, so playback
  keeps going with the screen locked or the app swiped away. A persistent
  notification (with a **Stop** action) shows while it's listening.

Full wire-format spec: [PROTOCOL.md](PROTOCOL.md).

## Known limits (of v1)

- **Raw PCM, no compression.** Uses ~1.6 Mbit/s of Wi-Fi. Fine at home,
  wasteful on a crowded 2.4 GHz band. Opus is the natural next step.
- **48 kHz only.** No resampler; Windows must be set to 48 kHz.
- **Manual IP pairing.** No mDNS / Bonjour discovery yet.
- **One receiver at a time.** No multicast, no per-room routing.
- **Latency ~100–200 ms.** Fine for music, noticeable on video, not for
  games.
- **Default output device only.** Can't stream a specific app (e.g. route
  Discord to phone but keep Spotify on speakers). That would need a
  virtual audio endpoint driver, which is out of scope for v1. See the
  "virtual audio device" discussion in the issues for context.

## Tech stack

| | |
|---|---|
| UI | Flutter (Dart) on both sides |
| Windows native | C++ — WASAPI capture, Winsock UDP, MMCSS thread priority |
| Android native | Kotlin — `DatagramSocket` + `AudioTrack` |
| Plumbing | Flutter `MethodChannel` on both platforms |

Dart never touches a PCM sample; the audio hot path is entirely native.

## Contributing

This started as a weekend project. PRs welcome, especially for the v1
limits listed above. See [BUILDING.md](BUILDING.md) for build setup and
[PROTOCOL.md](PROTOCOL.md) if you're touching the wire format.

## License

[MIT](LICENSE). Use it, fork it, ship it.
