# echo-go-librespot-magisk

Native **no-APK, no-JVM** Magisk module running [`devgianlu/go-librespot`](https://github.com/devgianlu/go-librespot) (`v0.10.8`, ZeroConf Spotify Connect) + a tiny native Android **AAudio** FIFO helper (`aaudio_pipe.c`) on Amazon Echo Show 5 2nd Gen (`cronos` / LineageOS 18.1 / `armeabi-v7a`).

## Architecture
- `go-librespot` (`GOOS=android GOARCH=arm GOARM=7`) advertises the Echo via Spotify Connect ZeroConf (zero login, unlimited multi-account on the LAN) and writes `s16le` 44.1 kHz stereo PCM to `/data/adb/go_librespot/audio.fifo`.
- `aaudio_pipe` (~180 lines of C linked against `libaaudio.so`) reads the FIFO and writes to Android AAudio (`AAUDIO_SHARING_MODE_SHARED`, `AAUDIO_USAGE_MEDIA`) so `AudioFlinger` mixes it cleanly with View Assist TTS and chimes. Auto-releases the AAudio stream after ~3s idle.
- Config lives at `/data/adb/go_librespot/config.yml` (auto-created on first boot using `DEVICE_NAME` from `/data/adb/echo_identity.conf` if present).
- Logs live at `/data/adb/go_librespot/daemon.log` (auto-capped ~256 KB).
