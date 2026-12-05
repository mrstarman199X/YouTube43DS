# YouTube43DS

A native YouTube client for AuroraOS on Nintendo 3DS.

**Status: early development — not yet playable.** This is the AuroraOS-native project, not a web shortcut. It does not modify OFF3DS or EasyRPG-for-AuroraOS.

## Goals

- Old Nintendo 3DS first; New 3DS enhancements optional.
- Native dual-screen interface with touch and physical controls.
- Search and browse videos, then play compatible streams with audio.
- Conservative network, memory and decoding budgets.
- Local thumbnail cache, history and saved-video library.
- CI-produced AuroraOS .bin builds so users do not need a compiler.

## Platform and playback path

AuroraOS's current C SDK has an experimental native video subsystem: H.264 (8-bit 4:2:0, Main/High) plus AAC in fragmented MP4, with separate video/audio tracks and HTTP Range support. Apps opt in with the SDK build's --video flag. The engine uses other ARM11 cores; Old 3DS has a 240p height limit.

Important: the AuroraOS video documentation (dated 2026-11-02) says the decoder and ARM11 engine had only been built and PC-demux tested; they had not yet played on a console. The provided VideoTest app is intended to validate it. This is the key hardware-validation gate before claiming playback works.

## Development status

| Component | Status |
|---|---|
| Native dual-screen app shell | Initial scaffold |
| AuroraOS video API | Present in SDK; hardware validation outstanding |
| YouTube search and metadata | Not implemented |
| Stream URL resolution and DASH track selection | Not implemented |
| Playback integration and UI | Not implemented |
| History and saved videos | Not implemented |
| Video-engine hardware probe | Source added; not built or console-tested |\n| CI-produced AuroraOS .bin | Not configured |

## Build

An AuroraOS C SDK build requires the SDK checkout, devkitARM and Python 3.8+. The YouTube43DS app must be built with video support enabled:

    python sdk/aurcc.py build app -o YouTube43DS.bin --video

The SDK runtime and video engine add about 2 MB. The repository includes tests/video_engine_probe.c, a small diagnostic app that starts the engine and watches its heartbeat. Build it with the AuroraOS SDK using: \n\n    python sdk/aurcc.py build tests/video_engine_probe.c -o VideoProbe.bin --video\n\nThis is only an engine-startup probe, not a YouTube player or proof that video playback works. No release build is available yet.

## References

- AuroraOS video design and limitations: https://github.com/TeamAuroraOS/AuroraOS/blob/main/docs/video.md
- AuroraOS VideoTest: https://github.com/TeamAuroraOS/AuroraOS/tree/main/sdk/examples/videotest
- AuroraOS C SDK: https://github.com/TeamAuroraOS/AuroraOS/tree/main/sdk
- Tube-3DS: https://github.com/LoganLieou/Tube-3DS — reference for YouTube InnerTube extraction and stream selection.
- FourthTube: https://github.com/erievs/FourthTube — additional 3DS YouTube client reference.
- Invidious: https://github.com/iv-org/invidious — optional metadata/search fallback; public instances are not assumed reliable.

Respect licenses of all dependencies and adapted code. No Tube-3DS or FourthTube source is copied into this initial scaffold.