# Architecture and implementation notes

## Target

Native AuroraOS C SDK app (AURC), launched from Home Menu. Old 3DS is the baseline. No browser/webview player.

## Planned layers

1. UI — native dual-screen pages, touch and buttons, thumbnail list.
2. YouTube provider — isolated InnerTube client; configurable client identity and graceful extraction failure. Invidious/Piped may be optional metadata fallbacks, never required public dependencies.
3. Network/stream — range-based reads and bounded buffering; never download a full video before playback.
4. Media — demux H.264/AAC MP4 and decode at conservative Old 3DS settings; audio/video clocks and seeking.
5. Library — local settings, history and saved videos.

## Platform constraints to validate

- SDK HTTP calls are synchronous and can freeze interaction during requests.
- SDK documents one TCP connection at a time; sockets and HTTP helpers share network ownership.
- HTTP response bodies are bounded; http_download supports chunked range downloads, but playback needs incremental reads.
- SDK exposes WAV sound playback, not a documented continuous audio stream sink.
- SDK exposes framebuffer access, but no documented video hardware decoder interface.

Media/audio integration is the main feasibility gate. Keep dependencies small until a minimal decoder/output proof works on actual hardware.

## Reference projects

Study Tube-3DS and FourthTube for API extraction, range streams, demux, decode, timing and Old 3DS tuning. Treat platform glue as non-portable until proven otherwise. Preserve attribution and license obligations when adapting code.