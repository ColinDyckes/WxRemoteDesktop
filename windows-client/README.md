# Wx Remote Desktop Windows native client V0.1.4
Experimental native Win32 C++17 client, no Qt/.NET/MFC or third-party DLLs.
Use Windows 10/11 with Media Foundation (N editions require Media Feature Pack).
Visual Studio 2026 (v145) or VS 2022 (v143), Desktop development with C++, Windows SDK.
Open WxRemoteDesktopClient.sln here, or the repository-root WxRemoteDesktop.sln.
Choose Release | x64; Build Solution. Outputs in build-vs/x64/Release.
The separate host/WxRemoteDesktopHost.sln builds the unchanged V0.1.3 host and monitor test.
Static runtime in both configurations. No CMake or FFmpeg required on the client.
Host still requires its separately installed FFmpeg.

Start host with an AVC encoder (e.g. h264_nvenc) and initially target 30fps.
Click Connect to open the modal dialog. Type a new Target Machine name or choose a saved target.
Enter the host IPv4, TCP port (48990 by default) and its 64-hex token; click Connect.
After successful pairing, the selected target is saved in %LOCALAPPDATA%/WxRemoteDesktop/WxRemoteDesktopTargets.json.
Previous HKCU settings are imported on first use. Tokens are encrypted with user-scoped Windows DPAPI and masked.
Forget token clears the selected target token and disables retries.
Only connect over an explicitly trusted private LAN or encrypted private VPN.
The existing protocol is NOT encrypted and does NOT authenticate the server.
Do not expose it to the Internet.

Fit resets viewport; +/- zoom from centre; Ctrl+wheel zooms around cursor;
middle-button drag or Pan toggle drag repositions the view locally. Normal left/right
mouse movement/clicks and wheel go to the remote. Middle-button is reserved for local pan.
Click video to give keyboard focus. Switch focus or disconnect to release keys/buttons.
Reconnect retains the last frame and viewport; automatic retry follows a previously
established connection loss or eight seconds without a completed frame, up to three attempts. Disconnect or edit connection settings
to cancel retries. No auto-connect on startup.

V0.1.1 Direct3D11 flip-discard three-buffer swap chain, bounded presentation latency
and buffered GDI fallback retained. V0.1.2 applies the same viewport transform
to rendering and input. TCP receive, AVC decode and input send use separate workers.
Compressed queue limited to eight access units / 32 MiB; overflow drops queued
dependent frames and waits for a self-contained SPS/PPS/IDR before recreating decoder.
Latest decoded frame replaces older completed frame. Counters show access units,
decoded, queued, dropped, input events accepted/packets sent, presented and deferred; VIDEO STALE
flags no new frame for two seconds, not proof of remote input failure. Input sent
is socket completion, not server acknowledgement. Renderer remains HWND-thread owned.
AVC only, CPU NV12-to-BGRA, BT.709 limited-range; no clipboard or fullscreen yet.
Physical responsiveness and 4K60 performance require testing.

V0.1.3: the hardware-capable D3D11 adapter is probed for H.264/NV12. The Media Foundation decoder receives a DXGI device manager for DXVA, and decoded GPU surfaces are copied on-GPU into an NV12 shader resource; GPU shader performs BT.709 limited-range colour conversion, zoom and scale. No GPU readback or CPU BGRA conversion on this path. Hardware availability, decoder setup and returned DXGI surfaces determine the active mode; failures switch to software BGRA at a self-contained IDR. Status identifies DXVA/GPU NV12 vs software/CPU BGRA; GPU hardware decode is only established on a compatible physical machine. The existing D3D11 swap chain remains triple buffered. Toolbar controls scale at startup DPI; ASCII window title.
