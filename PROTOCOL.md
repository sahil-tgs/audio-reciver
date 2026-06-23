# audio-reciver wire protocol (v1)

Raw uncompressed PCM audio from the PC sender to the phone receiver over UDP.

## Transport

- UDP. No handshake, no ACKs, no retransmission. Drops are expected on lossy networks; the receiver detects them via the sequence number.
- Default destination port on the receiver: **5005**.
- The sender knows the receiver's IPv4 via manual entry in the UI.

## Audio format

| Field        | Value                  |
|--------------|------------------------|
| Sample rate  | 48 000 Hz              |
| Channels     | 2 (stereo, interleaved L, R) |
| Sample type  | signed 16-bit, little-endian |
| Frames/packet| 256                    |
| Payload size | 256 × 2 × 2 = 1024 bytes |
| Audio/packet | ~5.333 ms              |
| Packet rate  | 187.5 packets/second   |
| Bandwidth    | ~1.56 Mbit/s (PCM only) + ~12 kbit/s header |

The sender requires the Windows output device to be running at 48 000 Hz. If
it is not, the sender refuses to start and tells the user how to fix it
(Sound settings → Device properties → Advanced → Default Format).

## Packet layout

```
 offset  size  field
 ------  ----  -------------------------------------------
   0      4    magic = "ARCV"  (0x41 0x52 0x43 0x56)
   4      4    seq, uint32 little-endian, monotonically increasing
   8      1    version = 1
   9      1    channels = 2
  10      2    sample_rate_hz / 1000, uint16 LE (e.g. 48)
  12   1024    PCM payload: 256 interleaved stereo frames, int16 LE
 ----  ----
 total 1036 bytes
```

The full packet is 1036 bytes, comfortably under a typical 1500-byte Ethernet
MTU, so no IP fragmentation.

## Receiver behaviour

- Listens on the configured UDP port (default 5005).
- Drops packets that don't start with `ARCV` or are shorter than 12 bytes.
- Tracks `seq` to estimate drop count; the count is exposed in the UI.
- Writes `packet[12..len)` directly into a `MODE_STREAM` AudioTrack at
  48 kHz / stereo / 16-bit, low-latency performance mode when available.
- Holds a ~60 ms jitter buffer (AudioTrack sizing): empirically enough to
  ride out transient Wi-Fi hiccups without adding noticeable delay.
- Runs the receive loop in a `mediaPlayback` foreground service that holds a
  Wi-Fi lock (`WIFI_MODE_FULL_LOW_LATENCY`) and a partial CPU wake lock, so
  playback continues with the screen off or the app backgrounded.

## Expected latency

On a quiet 5 GHz Wi-Fi LAN, end-to-end audio latency is typically
**100–200 ms** (WASAPI buffer + packetisation + network + AudioTrack buffer).
Fine for music; noticeable for video-sync and not suitable for games.

## Out of scope for v1

- Sample-rate conversion (sender refuses non-48 kHz)
- Audio compression (Opus / AAC)
- Service discovery (mDNS / Bonjour)
- Authentication / encryption
- More than one receiver simultaneously
- iOS receiver
