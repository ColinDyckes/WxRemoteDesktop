# Wx Remote Desktop Windows native client V0.1.1
Experimental native Win32 C++17 client, no Qt/.NET/MFC or third-party DLLs.
Use Windows 10/11 with Media Foundation (N editions require Media Feature Pack).
Visual Studio 2026 (v145) or VS 2022 (v143), Desktop development with C++, Windows SDK.
Open WxRemoteDesktopClient.sln here, or the repository-root WxRemoteDesktop.sln.
Choose Release | x64; Build Solution. Outputs in build-vs/x64/Release.
The separate host/WxRemoteDesktopHost.sln builds the unchanged V0.1.3 host and monitor test.
Static runtime in both configurations. No CMake or FFmpeg required on the client.
Host still requires its separately installed FFmpeg.

Start host with an AVC encoder (e.g. h264_nvenc) and initially target 30fps.
Enter the host IPv4, TCP port (48990 by default) and its 64-hex token; click Connect.
Click video to give keyboard focus; fit-to-window, left/right/middle click, drag,
wheel and virtual-key input. Switch focus or disconnect to release keys/buttons.
Token not persisted, and is cleared from the edit field after Connect.
Only connect over an explicitly trusted private LAN or encrypted private VPN.
The existing protocol is NOT encrypted and does NOT authenticate the server.
Do not expose it to the Internet.

First-pass decoder advertises only AVC; native Microsoft synchronous H.264 decoder,
CPU NV12-to-BGRA conversion. V0.1.1 presents completed frames through a Direct3D 11
flip-discard swap chain with three buffers, non-blocking frame-latency gate and
VSync. Parent window clips its child video canvas. If Direct3D fails, GDI composes
off-screen and performs one final blit; no black clear of the visible canvas.
Status identifies the actual GPU/WARP/GDI renderer. Decoder and protocol are unchanged.
This is not yet an optimized 4K60 decoder. BT.709 limited-range
conversion assumed. Ordered AUs are never intentionally dropped after stream start;
latest completed decoded frame replaces older decoded frame in a bounded mailbox.
No HEVC, zoom/pan, clipboard, full-screen mode, stored credentials or automatic
reconnect yet. Unverified physical device performance and input.
