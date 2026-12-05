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

## Platform

Target the AuroraOS C SDK (AURC app container), installed under SD:/Aurora/Apps/C/. Launch through AuroraOS Home Menu for OS-managed GPU, audio and network services.

## Development status

| Component | Status |
|---|---|
| Native dual-screen app shell | Initial scaffold |
| YouTube search and metadata | Not implemented |
| Stream URL resolution | Not implemented |
| Video/audio decoding | Not implemented |
| Playback, seeking and A/V sync | Not implemented |
| History and saved videos | Not implemented |
| CI-produced AuroraOS .bin | Not configured |

## Engineering constraint

The public AuroraOS C SDK documents graphics, input, WAV playback, HTTP(S), and a constrained BSD socket API. It does not currently document a video decoder or continuous streaming audio/video output API. A real player therefore needs decoder/output integration compatible with AuroraOS; a standard 3DS homebrew binary cannot simply be dropped into an AuroraOS app.

## Build

A local build currently requires the AuroraOS SDK's documented devkitARM and Python toolchain. From an AuroraOS source checkout, the SDK build command is:

    python sdk/aurcc.py build app -o YouTube43DS.bin

A prebuilt CI/release workflow is a project goal; no release build is available yet.

## References

- AuroraOS C SDK: https://github.com/TeamAuroraOS/AuroraOS/tree/main/sdk
- Tube-3DS: https://github.com/LoganLieou/Tube-3DS — reference for YouTube InnerTube extraction and 3DS playback architecture.
- FourthTube: https://github.com/erievs/FourthTube — additional 3DS YouTube client reference.
- Invidious: https://github.com/iv-org/invidious — optional frontend/API ecosystem; public instances are not assumed reliable.

Respect licenses of all dependencies and adapted code. No Tube-3DS or FourthTube source is copied into this initial scaffold.