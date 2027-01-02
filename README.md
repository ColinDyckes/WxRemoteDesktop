# Wx Remote Desktop — Android 0.1.13 / Windows host 0.1.6 proof of concept

Independent C++ remote desktop experiment. Windows host and Android ARM64 client.
**Experimental, not an accepted release.** Do not expose TCP 48990 to the Internet.
Use an explicitly selected trusted private LAN interface or an authenticated private
VPN (e.g. WireGuard). The protocol authenticates a paired client with HMAC-SHA256
but does **not** provide encryption or server identity; an active on-path attacker
can relay or modify it. Possession of the persistent pairing secret authorizes control without a local confirmation.
Never use on public/untrusted networks, or for sensitive work without a secure VPN.

## Windows host

Requirements: Windows 10/11, Visual Studio 2022 C++ desktop tools, CMake 3.21+
and a separately obtained trusted FFmpeg Windows build with ddagrab and the
chosen H.264 encoder. FFmpeg is not bundled. This first revision uses FFmpeg
as a native capture/encode subprocess, not a direct linked DXGI/MF pipeline.

From a VS developer prompt:

```powershell
cmake -S host -B build-host -A x64
cmake --build build-host --config Release
.\build-host\Release\WxRemoteDesktopHost.exe 192.168.1.20 C:\ffmpeg\bin\ffmpeg.exe 60 80 h264_nvenc
```

Replace the IP and FFmpeg path. Use the PC's actual local LAN or VPN IPv4 address.
Windows firewall: allow TCP 48990 only on the explicitly trusted private network.
No external port forwarding. Exit with Ctrl+C; the encoder is in a kill-on-close job.
Set the display to 3840x2160 and 100% scaling if that is the intended test.
The host supports selecting one active landscape display up to 4096x2160 (even
dimensions), without changing the Windows display arrangement. The dialog shows
Windows GDI display numbers, monitor names, current resolution and refresh, and
persists the selected display. The actual DXGI adapter/output pair is used for
capture and the absolute input coordinates use the Windows virtual desktop.
`--list-monitors` lists the mapping; `--monitor 2` selects GDI Display 2 using
saved settings. The display numbering should be confirmed by name and resolution.
Choose FPS `auto` or 15–120 and bitrate 5–150 Mbps. Effective integer FPS is
capped at the current selected display refresh (fractional refresh rounds down),
rechecked at connection; a change to the selected geometry or refresh ends the
session safely. Start with 30fps/50Mbps to isolate GPU/decoder issues.
Existing numeric FPS settings and pairing tokens are retained.
Encoder choices:
- h264_nvenc ( NVIDIA; D3D11 capture directly to encoder)
- h264_qsv (Intel; first version downloads/converts then encodes)
- h264_amf (AMD; first version downloads/converts then encodes)
- libx264 (CPU-only diagnostic fallback; not expected to sustain 4K60 on every PC)

Check `ffmpeg -filters` for ddagrab and `ffmpeg -encoders` for the encoder.
Double-click the host to open its native configuration dialog. Settings are saved
to %LOCALAPPDATA%\WxRemoteDesktop\WxRemoteDesktopHost.json. The random 64-hex-digit
token is retained using Windows DPAPI; copy it from the dialog or console.
Android stores connection settings in app-private JSON with the token encrypted
using Android Keystore. No YES prompt: a correct HMAC accepts the client.
Host 0.1.6 requires no Android upgrade from 0.1.8; wire protocol unchanged.

Choose auto to probe real capture/encoding output, preferring compatible hardware
HEVC, then hardware AVC, then libx264. Explicit h264_qsv retains the proven
MiniPC path. HEVC equivalents: hevc_qsv, hevc_nvenc, hevc_amf. The client
can disable HEVC in Connect and retries AVC if HEVC decoding fails.
A failed encoder or lost connection terminates the session and releases injected
held buttons/keys. Host runs in the interactive desktop, not as a service;
UAC secure desktop, Windows login and elevated apps are outside scope.

Host 0.1.4 keeps the listening socket available after capture failures. It
checks for the normal interactive desktop, waits briefly for it to return,
re-enumerates the selected display, and retries a classified capture failure
once with a fresh FFmpeg process. It never captures or switches to the secure
desktop. While streaming, the ten-second no-progress watchdog ends the session
and releases held input; the next connection starts a fresh decoder stream.
The existing stream protocol has no error/status frame, so a failed startup
closes the connection and records the reason in the host log. The idle listener
logs desktop/session transitions and remains ready without running FFmpeg.
Test lock/unlock, display sleep/wake, and reconnect after extended idle time;
actual Windows DXGI recovery is a device test, not proven by unit tests.

Host 0.1.5 requests Windows display/system execution state only after
authentication and valid client capabilities. It waits up to 500 ms for the
display to settle before capture, reasserts the request before the existing
capture retry, and restores the previous thread execution state on every
session exit, including a failed probe or disconnect. There is no request
while idle. API success is not proof that a physically powered-off monitor
can wake or that DXGI capture will succeed. Explicit user sleep, secure
desktop capture, login, service operation and encrypted transport are
outside this release. Test with Windows display timeout and with the monitor
physically off; inspect Power and Capture diagnostic lines.

Host 0.1.6 runs the interactive capture/listener worker under a lightweight
supervisor. Two consecutive confirmed DXGI access denials on the normal
desktop recycle the whole worker, retaining saved configuration and pairing.
The supervisor waits for worker exit before starting another, limits restarts
to three per minute, and does not restart on ordinary encoder errors,
unauthenticated attempts, or a locked/secure desktop. Ctrl+C stops the host;
no service, startup registration, or wire protocol changes. Android 0.1.13 automatically reconnects after a worker restart; older clients
may require manual reconnect. Physical recovery remains to be tested.

## Android client

V0.1.13 retries ordinary connect failures as well as lost established
connections: up to five fresh TCP/HMAC handshakes, with 0.5, 1, 2, 4 and
8 second delays. TCP connection, pairing challenge and stream header have
separate 5, 7 and 45 second deadlines (long encoder probing can time out).
No authentication success is claimed until a valid video header arrives.
A first-frame deadline is eight seconds. A new socket and generation retire
old events; invalid protocol data stops rather than retries. The existing
Disconnect button cancels attempts and pending delays; background pause and
foreground resume retain their existing lifecycle. Same token, profile,
decoder and wire protocol; preserve zoom/pan on automatic recovery. A manual
new target still starts fitted. Actual Android reconnect must be device-tested.

V0.1.2 restores Android system-bar insets using the Wx File Explorer API 35
theme opt-out, and stops continuous redraws when disconnected. No host, protocol
or decoder changes. Install over the persistently signed V0.1.1.

V0.1.1 is a signing-only update: the CI APK is signed with a persistent project
key. The previous debug APK must be uninstalled before installing this build;
subsequent APKs signed with the same key are intended to install over it.

Qt 6.8.3 Widgets, NDK r26b, API 35 / minimum API 30 (Android 11+).
Based on user's Wx Android Template 0.1.4 (Vivid Blue, shell, dialog, keyboard
insets). Uses Qt Network for the transport and C++ NDK MediaCodec directly,
with output to an Android SurfaceTexture and OpenGL ES external-texture shader
(no decoded-frame CPU readback). Android selects the decoder; actual codec,
hardware acceleration and sustained performance require device testing.

Use the Qt Android ARM64 kit (Qt Creator), or configure with its qt-cmake:

```sh
/path/to/Qt/6.8.3/android_arm64_v8a/bin/qt-cmake -S android-client -B build-android \
  -DQT_HOST_PATH=/path/to/Qt/6.8.3/gcc_64 \
  -DANDROID_SDK_ROOT=/path/to/android-sdk \
  -DANDROID_NDK_ROOT=/path/to/android-sdk/ndk/26.1.10909125 \
  -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-30
cmake --build build-android --target apk
```

Use Connect; enter host IPv4, port and token once. Toolbar:
- **Keyboard** opens Android keyboard; committed Unicode text is sent to Windows.
- Physical USB/Bluetooth keyboard: standard virtual keys, modifiers, navigation,
  function keys and common punctuation; non-US layouts, AltGr and keypad
  distinctions need tests. IME composition is local; committed text only.
- S Pen tap/drag, hover, finger direct touch, mouse move/buttons/wheel are forwarded. Stationary 500 ms stylus/finger press sends right-click; a moving press starts left drag.
- **Pan** switches pointer/touch/stylus to local pan; pinch or wheel zooms, no
  remote click in this mode. +/− zoom around centre; Fit resets. Direct mode
  maps positions through current viewport; wheel scrolls Windows. Ctrl+wheel zooms.
- Backgrounding releases input and pauses local decoding while retaining the authenticated TCP session where Android permits. Foreground resumes on the next keyframe, or reconnects automatically using saved credentials when the socket or graphics context cannot be restored. Android process termination still requires launching the app and tapping Connect.

The command/status bars stay visible. 8ms GUI redraw requests are independent of
incoming frames but display refresh is controlled by OS/Qt. No claim of 120Hz
panning yet; verify actual cadence on device. Host captures the cursor in video
so cursor latency is still network-dependent. No local cursor overlay yet.

## Protocol
One ordered full-duplex TCP connection (video host→client, input client→host).
32-byte random challenge; client HMAC-SHA256(challenge, ASCII token).
After HMAC, client sends a 4-byte little-endian codec capability mask (AVC=1, HEVC=2). Host sends a 16-byte header (WXR1 AVC or WXR2 HEVC, width, height, fps), then size-prefixed Annex-B access units.
FFmpeg inserts AUD markers; host waits for the next AUD (one-picture framing
latency). Decoder requires SPS/PPS plus first IDR for AVC, VPS/SPS/PPS plus an IRAP for HEVC. Queue bounded to
12 access units / 32 MiB; overload disconnects rather than silently discarding
dependent pictures. Input protocol fixed 16 bytes, validated on host.
No UDP, audio, discovery, clipboard, encryption, reconnect or adaptive bitrate.
Never use outside trusted LAN/VPN. Future: native DXGI/MF or direct vendor
encoder, authenticated encryption, lower latency framing, local cursor,
multi-monitor, independently paced rendering, Windows client.

## Verification and first device test
Host/Android build and physical end-to-end test required. Run shared tests:
```sh
g++ -std=c++17 -Wall -Wextra -Werror tests/protocol_test.cpp -o protocol_test
./protocol_test
ffmpeg -hide_banner -loglevel error -f lavfi -i testsrc2=size=3840x2160:rate=30 \
  -frames:v 30 -c:v libx264 -preset ultrafast -tune zerolatency -threads 4 \
  -g 15 -bf 0 -bsf:v h264_metadata=aud=insert -f h264 sample.h264
g++ -std=c++17 -Wall -Wextra -Werror tests/stream_test.cpp -o stream_test
./stream_test sample.h264
```
Test 30 first, then 60 and 120 if hardware allows. Verify static text, edge/corner
cursor mapping, S Pen hover/tap/drag, physical keyboard Ctrl/Shift/Alt shortcuts,
keyboard cover typing, Samsung OSK, Bluetooth mouse wheel and dragging,
zoom/pan, reconnection, disconnect/release keys, foreground/background.
Record decoder FPS, actual screen resolution, GPU utilization, latency and issues.


## Diagnostics (host 0.1.2 / Android 0.1.6)
Two-finger pinch and simultaneous midpoint pan work in either direct or Pan mode;
a second finger cancels the pending direct touch/drag, and lifting one finger
does not send a new remote click. Single finger Pan, stylus, keyboard and mouse
paths remain as before. Device-specific gesture delivery must be tested.
The Android **Stats** button shows a toggleable overlay. **Copy Diagnostics**
copies the latest sample and up to 16 KiB of recent UTC log using Android ClipboardManager.
**Export Diagnostics** saves a ZIP of all retained timestamped logs (including previous
versions) to Downloads without storage permission. It does not include configuration.
Install updates over the existing app to preserve logs and saved settings.
A timestamped log is in the Android app-private logs directory (8 MiB per run cap).
It records stream/lifecycle and decoder errors, bytes/AU reception, decoder
submission/output, queue depth, SurfaceTexture timestamp change and Qt
frameSwapped presentation counts (not physical panel scanout), rate and stage age,
input packet count only (never input content), and stall classification.
The host prints its log location under %LOCALAPPDATA%\WxRemoteDesktop\logs
(timestamp UTC, 16 MiB per run cap). FFmpeg progress and stderr are drained by
a dedicated thread; host snapshots show reported output frames, duplicate/drop
counts, pipe and parsed AU flow, complete sends/bitrate, slow send duration,
pending send, input packet count and stage age. Actual DXGI capture FPS separate
from encoded output cannot be obtained from this subprocess without additional
capture instrumentation; the display Hz and requested FPS are logged separately.
The 2-second stall classifications remain diagnostic only during ordinary playback.
When backgrounded, the client releases remote input and disconnects; on return
it reconnects automatically using saved credentials and preserves zoom/pan.
It abandons the old SurfaceTexture before joining the decoder and creates a new
surface for each stream. It polls the texture while decoded output exists, and
background recovery waits for the first new texture presentation (not merely a
submitted keyframe); up to three attempts, with bounded connection and video
watchdogs. Pairing and host encoder behavior are unchanged. Device lifecycle
timing and diagnostic export still require physical validation.
The wire protocol is unchanged from host 0.1.1/client 0.1.3, so either can be
used for isolated testing; both new versions are recommended for correlated logs.

## Android 0.1.6 gesture and receive diagnostics
The Refresh button redraws the complete canvas and window without changing zoom,
pan, pairing, or decoder. Touch/pan completion requests the same refresh; logs
record gesture begin/end, focus loss, Fit/Refresh, paint and swap. Stats provides
a Two finger checkbox (default on) for A/B testing; when off, multi-touch is
ignored without generating remote clicks. The video redraw poll is independent
of gesture state; the display quad is clipped with source UVs preserved. Receive
parsing yields after four access units, defers at eight queued AUs for up to 300 ms,
and recovers by reconnecting (never discarding arbitrary inter-frames). Recovery
is limited to three overload incidents per minute. No change to Windows host,
wire format, target encoding or codec selection. Actual Android compositor
behavior and gesture regression require device validation.

## Android 0.1.7 presentation gate experiment
Gesture updates only replace viewport state. A single GUI timer requests latest-texture
paints with 8 ms normal and 16 ms gesture intervals, coalescing requests until Qt
reports a swap (100 ms lost-update watchdog). Ending a gesture requests a final
latest-frame repaint, and SurfaceTexture may skip obsolete decoded buffers. The
compressed stream is not paused or purged. Stats includes gate requests,
coalesces, watchdogs and estimated skipped decoded timestamps; these are not
content-uniqueness measurements. Stats also offers Resync video, a deliberate
reconnect with a fresh decoder/surface and preserved viewport when Refresh does
not recover. Host, pairing and wire format are unchanged. Physical testing is
required; this is not a confirmed fix for the stale-picture issue.

## Android 0.1.8 — native Player-derived live renderer (player-pipeline branch)
The native renderer is selectable in Connect and enabled by default. It adapts
Wx Player V0.1.35's native EGL shader, detached SurfaceTexture, callback handler
and independent rendering-thread architecture with permission from the owner.
The existing MediaCodec worker receives every ordered network access unit;
only completed decoded output can be superseded. Hold at most one pending codec
output index plus one released-to-SurfaceTexture frame. The renderer acquires on
the frame callback and completes the EGL swap before acknowledging the slot.
Qt sends only latest viewport geometry and never draws native video pixels.
A non-interactive Android TextureView presents the video; the Qt canvas beneath
retains all touch, stylus, mouse and keyboard handling. Stats is in the layout,
not over the native texture. Uncheck the renderer in Connect for legacy Qt
presentation. No host or transport changes; authentication failure on reconnect
is a separate outstanding issue. New surface lifecycle, gesture routing and
4K60/120 performance require physical validation.

## Android 0.1.9 — dedicated network worker

Host 0.1.3 remains unchanged. The Android client uses a dedicated QThread for
TCP reception, challenge/caps, bounded access-unit framing and input writes.
Ordered compressed access units go directly to the decoder queue; GUI negotiates
the native output surface once per session and owns only UI and viewport controls.
Worker and decoder use session generations to reject old input and frames.
A separate watchdog logs GUI and network heartbeat ages plus RX/decode/present
counters even if the GUI is frozen. Export Diagnostics includes watchdog logs.
The existing two renderer choices remain. Physical stability and cursor alignment
are still to be tested. Later host work: enumerate available AVC/HEVC encoder
options with hardware probes, including NVIDIA HEVC.

## Android V0.1.10 — video canvas alignment and UI recovery

Native overlay placement uses physical-pixel coordinates relative to the top-level
Qt widget, anchored to the matching Android Qt native view (root fallback) and
translated into Android FrameLayout margins, not mixed global/screen origins.
Geometry diagnostics report selected anchor, requested and measured bounds.
The application-active transition and resumed GUI heartbeat reassert Qt repaint,
release stale gesture state and refresh the native viewport without reconnecting
or resetting zoom. Network, decoder, native renderer and Windows host unchanged.
Physical alignment and focus recovery are not yet verified.
