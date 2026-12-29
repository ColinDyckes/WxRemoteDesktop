# Shared video-processing area
Sibling of host, android-client and windows-client. Platform-neutral representation
and conversion in frame.hpp; native Windows Media Foundation backend in windows/.
The existing Android MediaCodec/EGL and host FFmpeg pipelines are intentionally untouched.
Future authorised refactoring can place reusable scheduling, codec and geometry utilities
here; keep native platform adapters separate. Existing common/ remains the wire protocol
and already-shared utilities. No duplicate copy of protocol.hpp.

Windows V0.1.1 adds windows/presenter.*: HWND-owned D3D11 flip-discard triple-buffered
presentation with a bounded frame-latency gate; the CPU frame representation is unchanged.
