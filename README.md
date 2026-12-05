# YouTube

A native YouTube client for AuroraOS on Nintendo 3DS.

**Status: live catalogue/search implemented; playback is integrated but still requires console validation.** This is the AuroraOS-native project, not a web shortcut. It does not modify OFF3DS or EasyRPG-for-AuroraOS.

## Goals

- Old Nintendo 3DS first; New 3DS enhancements optional.
- Native dual-screen interface with touch and physical controls.
- Live trending feed and video search through the Invidious API.\n- Video thumbnails, titles, channels, view counts and durations.\n- H.264/AAC adaptive-track selection and AuroraOS video-engine playback path.
- Conservative network, memory and decoding budgets.
- Local thumbnail cache, history and saved-video library.
- CI-produced AuroraOS .bin builds so users do not need a compiler.

## Platform and playback path

AuroraOS's current C SDK has an experimental native video subsystem: H.264 (8-bit 4:2:0, Main/High) plus AAC in fragmented MP4, with separate video/audio tracks and HTTP Range support. Apps opt in with the SDK build's --video flag. The engine uses other ARM11 cores; Old 3DS has a 240p height limit.

Important: the AuroraOS video documentation (dated 2026-11-02) says the decoder and ARM11 engine had only been built and PC-demux tested; they had not yet played on a console. The provided VideoTest app is intended to validate it. This is the key hardware-validation gate before claiming playback works.

## Development status

| Component | Status |
|---|---|
| Native dual-screen app UI | Implemented: feed, search keyboard, thumbnails, selection and playback controls |
| AuroraOS video API | Present in SDK; hardware validation outstanding |
| Live trending feed and search | Implemented through Invidious API; server availability varies |
| H.264/AAC adaptive stream selection | Implemented; Old 3DS playback test outstanding |
| Dual-screen video browsing and playback controls | Implemented; hardware validation outstanding |
| History and saved videos | Not implemented |
| Official AuroraOS VideoTest build | Previously compiled; console test still required |\n| YouTube app package | Build workflow now outputs `YouTube.bin` with an embedded Home Menu icon |

## Build

An AuroraOS C SDK build requires the SDK checkout, devkitARM and Python 3.8+. The YouTube app includes live trending/search requests, thumbnail caching, adaptive-format selection and playback controls. Build it with video support enabled:

    python sdk/aurcc.py build app -o YouTube.bin --video\n\nCopy `YouTube.bin` to `SD:/Aurora/Apps/C/YouTube.bin`. AuroraOS displays the app as **YouTube** in its Home Menu. The repository remains named `YouTube43DS`.

The SDK runtime and video engine add about 2 MB. The CI workflow builds both the upstream AuroraOS VideoTest app and the YouTube app with `--video`. Download the `YouTube-AuroraOS-build` artifact from the Actions run. VideoTest remains a separate decoder diagnostic. The YouTube app requests live results from a public Invidious instance; the first available instance is selected at runtime. Video playback is attempted only when the service offers separate H.264 MP4 and AAC MP4 tracks with byte-range metadata. Hardware playback on an Old 3DS still needs to be verified.

## References

- AuroraOS video design and limitations: https://github.com/TeamAuroraOS/AuroraOS/blob/main/docs/video.md
- AuroraOS VideoTest: https://github.com/TeamAuroraOS/AuroraOS/tree/main/sdk/examples/videotest
- AuroraOS C SDK: https://github.com/TeamAuroraOS/AuroraOS/tree/main/sdk
- Tube-3DS: https://github.com/LoganLieou/Tube-3DS — reference for YouTube InnerTube extraction and stream selection.
- FourthTube: https://github.com/erievs/FourthTube — additional 3DS YouTube client reference.
- Invidious: https://github.com/iv-org/invidious — optional metadata/search fallback; public instances are not assumed reliable.

Respect licenses of all dependencies and adapted code. No Tube-3DS or FourthTube source is copied into this app.