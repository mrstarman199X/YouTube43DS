#include <aurora_app.h>

/*
 * Hardware probe for AuroraOS's experimental video engine.
 * This checks engine startup and its heartbeat only; it does not prove
 * that a stream decodes or plays. The upstream SDK docs require console tests.
 */
int main(void) {
  bool started = false;
  uint32_t last_heartbeat = 0;
  uint32_t last_report = 0;
  VideoStats stats;
  const char *message = "Press A to start the video engine";

  while (app_loop()) {
    uint32_t keys = hid_keys_down();
    if (keys & KEY_START) break;
    if ((keys & KEY_A) && !started) {
      started = video_engine_start();
      message = started ? "Engine started; observing heartbeat" : video_error();
      last_heartbeat = 0;
    }
    if ((keys & KEY_B) && started) {
      video_engine_stop();
      started = false;
      message = "Engine stopped";
    }

    gfx_clear(SCREEN_TOP, RGB(12, 14, 20));
    gfx_print(SCREEN_TOP, 12, 12, FONT_TITLE, COLOR_WHITE, "YouTube43DS video probe");
    gfx_print(SCREEN_TOP, 12, 52, FONT_REGULAR, COLOR_WHITE, "Old 3DS height limit: %dp", video_height_limit());
    gfx_print(SCREEN_TOP, 12, 82, FONT_SMALL, COLOR_GRAY, "Engine: %s", started ? "running" : "stopped");
    gfx_print(SCREEN_TOP, 12, 108, FONT_SMALL, COLOR_WHITE, "%s", message);

    gfx_clear(SCREEN_BOTTOM, RGB(24, 26, 32));
    if (started) {
      video_stats(&stats);
      gfx_print(SCREEN_BOTTOM, 12, 12, FONT_BOLD, COLOR_WHITE, "Engine diagnostics");
      gfx_print(SCREEN_BOTTOM, 12, 42, FONT_SMALL, COLOR_WHITE, "Cores: %d   Heartbeat: %lu", stats.cores, (unsigned long)stats.heartbeat);
      gfx_print(SCREEN_BOTTOM, 12, 66, FONT_SMALL, COLOR_WHITE, "Video engine is alive; no stream loaded.");
      if (stats.heartbeat == last_heartbeat && sys_millis() - last_report > 3000u)
        gfx_print(SCREEN_BOTTOM, 12, 92, FONT_SMALL, COLOR_ORANGE, "WARNING: heartbeat has not advanced");
      last_heartbeat = stats.heartbeat;
      last_report = sys_millis();
    } else {
      gfx_print(SCREEN_BOTTOM, 12, 12, FONT_REGULAR, COLOR_WHITE, "A: start engine");
      gfx_print(SCREEN_BOTTOM, 12, 38, FONT_REGULAR, COLOR_WHITE, "B: stop engine");
      gfx_print(SCREEN_BOTTOM, 12, 64, FONT_SMALL, COLOR_GRAY, "START: exit");
    }
  }
  if (started) video_engine_stop();
  return 0;
}