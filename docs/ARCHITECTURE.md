# Architecture and implementation notes

## Target

Native AuroraOS C SDK app (AURC), launched from Home Menu. Old 3DS is the baseline; video height must stay at or below the SDK's 240p limit there.

## Native playback subsystem

AuroraOS SDK includes an experimental player enabled by the aurcc.py --video build flag. It accepts separate fragmented-MP4 H.264 video and AAC audio tracks, reads them with HTTP Range requests, demuxes on ARM9 and decodes on ARM11 cores. video_height_limit() reports 240 on Old 3DS and 480 on a New 3DS at full power.

Do not reinvent the decoder before testing this subsystem. The upstream docs dated 2026-11-02 explicitly say it had not yet played on a console; only the demuxer had been checked against ffprobe. First milestone is adapting/running the upstream VideoTest with the exact SDK version and validating on Old 3DS.

## Planned layers

1. UI — native dual-screen pages, touch/buttons, thumbnail list and playback controls.
2. YouTube provider — InnerTube client for search and video metadata; configurable client identity and graceful extraction failure. Invidious/Piped may be optional fallbacks, never required public dependencies.
3. DASH resolver — choose a compatible H.264 video representation and AAC audio representation within the Old 3DS 240p ceiling; extract each fragmented-MP4 URL, byte length, and initialization/index boundary required by VideoTrackUrl.
4. Playback — feed VideoTrackUrl pairs to video_open_urls(), call video_pump() every app-loop pass, and implement pause, seek, buffering, error and end states.
5. Library — local settings, history and saved videos.

## Platform constraints

- Build with aurcc.py --video; it adds about 2 MB for the engine.
- The server must support byte Range requests and return HTTP 206.
- SDK player does not parse DASH manifests; the app must resolve the two tracks and supply size and index_end.
- Old 3DS runs decode on one ARM11 core; target 144p/240p streams and measure dropped frames before exposing quality choices.
- During playback, the top screen belongs to video; do not draw over it. Keep bottom-screen presents to a few per second.
- The upstream video docs say console playback is unverified; do not claim a working player until tested.

## Reference projects

Study Tube-3DS and FourthTube for YouTube extraction, stream selection, and robust API handling. Their libctru platform glue is not needed for the AuroraOS video engine and must not be copied blindly. Preserve attribution and license obligations for any adapted code.