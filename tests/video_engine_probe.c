#include <aurora_app.h>

/* Hardware probe for the experimental AuroraOS video engine.
 * Engine startup/heartbeat only: this does not prove stream playback. */
int main(void) {
  bool started = false;
  uint32_t last_heartbeat = 0, heartbeat_changed_at = 0;
  VideoStats stats;
  const char *message = "Press A to start the video engine";
  while (app_loop()) {
    uint32_t keys = hid_keys_down();
    if (keys & KEY_START) break;
    if ((keys & KEY_A) && !started) {
      started = video_engine_start();
      message = started ? "Engine started; observing heartbeat" : video_error();
      video_stats(&stats); last_heartbeat = stats.heartbeat; heartbeat_changed_at = sys_millis();
    }
    if ((keys & KEY_B) && started) {
      video_engine_stop(); started = false; message = "Engine stopped";
    }
    gfx_clear(SCREEN_TOP, RGB(12, 14, 20));
    gfx_print(SCREEN_TOP, 12, 12, FONT_TITLE, COLOR_WHITE, "YouTube43DS video probe");
    gfx_print(SCREEN_TOP, 12, 52, FONT_REGULAR, COLOR_WHITE, "Old 3DS height limit: %dp", video_height_limit());
    gfx_print(SCREEN_TOP, 12, 82, FONT_SMALL, COLOR_GRAY, "Engine: %s", started ? "running" : "stopped");
    gfx_print(SCREEN_TOP, 12, 108, FONT_SMALL, COLOR_WHITE, "%s", message);
    gfx_clear(SCREEN_BOTTOM, RGB(24, 26, 32));
    if (started) {
      video_stats(&stats);
      if (stats.heartbeat != last_heartbeat) { last_heartbeat = stats.heartbeat; heartbeat_changed_at = sys_millis(); }
      gfx_print(SCREEN_BOTTOM, 12, 12, FONT_BOLD, COLOR_WHITE, "Engine diagnostics");
      gfx_print(SCREEN_BOTTOM, 12, 42, FONT_SMALL, COLOR_WHITE, "Cores: %d   Heartbeat: %lu", stats.cores, (unsigned long)stats.heartbeat);
      gfx_print(SCREEN_BOTTOM, 12, 66, FONT_SMALL, COLOR_WHITE, "No stream loaded; playback not tested.");
      if (sys_millis() - heartbeat_changed_at > 3000u)
        gfx_print(SCREEN_BOTTOM, 12, 92, FONT_SMALL, COLOR_ORANGE, "WARNING: heartbeat stopped advancing");
      gfx_print(SCREEN_BOTTOM, 12, 216, FONT_SMALL, COLOR_GRAY, "B: stop   START: exit");
    } else {
      gfx_print(SCREEN_BOTTOM, 12, 12, FONT_REGULAR, COLOR_WHITE, "A: start engine");
      gfx_print(SCREEN_BOTTOM, 12, 38, FONT_REGULAR, COLOR_WHITE, "START: exit");
    }
  }
  if (started) video_engine_stop();
  return 0;
}