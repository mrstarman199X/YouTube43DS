#include <aurora_app.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

/* YouTube43DS: AuroraOS-native UI scaffold, not yet a video player. */
typedef enum { PAGE_HOME = 0, PAGE_SEARCH, PAGE_LIBRARY, PAGE_SETTINGS, PAGE_COUNT } Page;
static const char *page_names[PAGE_COUNT] = { "Home", "Search", "Library", "Settings" };
static Page current_page = PAGE_HOME;
static void header(Screen s, const char *name) {
  gfx_rect(s, 0, 0, gfx_width(s), 34, 0x181818);
  gfx_print(s, 10, 7, FONT_BOLD, 0xFFFFFF, "%s", name);
  gfx_rect(s, 0, 34, gfx_width(s), 2, 0xD92727);
}
static void nav(void) {
  const int x[4] = { 4, 82, 160, 238 }; int i;
  gfx_rect(SCREEN_BOTTOM, 0, 198, 320, 42, 0x151515);
  for (i = 0; i < PAGE_COUNT; ++i) {
    uint32_t c = (i == (int)current_page) ? 0xFFFFFF : 0x888888;
    if (i == (int)current_page) gfx_round_rect(SCREEN_BOTTOM, x[i], 203, 74, 32, 5, 0x303030);
    gfx_print(SCREEN_BOTTOM, x[i] + 6, 213, FONT_SMALL, c, "%s", page_names[i]);
  }
}
static void draw(void) {
  gfx_clear(SCREEN_TOP, 0x101010); gfx_clear(SCREEN_BOTTOM, 0x101010);
  switch (current_page) {
    case PAGE_HOME:
      header(SCREEN_TOP, "YouTube43DS");
      gfx_print(SCREEN_TOP, 12, 55, FONT_TITLE, 0xFFFFFF, "Your videos.");
      gfx_print(SCREEN_TOP, 12, 87, FONT_REGULAR, 0xB8B8B8, "A native YouTube experience for AuroraOS.");
      gfx_round_rect(SCREEN_TOP, 12, 128, 376, 70, 8, 0x202020);
      gfx_print(SCREEN_TOP, 24, 144, FONT_BOLD, 0xFFFFFF, "Feed integration is not built yet");
      gfx_print(SCREEN_TOP, 24, 169, FONT_SMALL, 0xA0A0A0, "Search and playback are next milestones.");
      header(SCREEN_BOTTOM, "Browse"); gfx_print(SCREEN_BOTTOM, 12, 58, FONT_REGULAR, 0xFFFFFF, "Choose a section below."); break;
    case PAGE_SEARCH:
      header(SCREEN_TOP, "Search YouTube"); gfx_print(SCREEN_TOP, 12, 55, FONT_TITLE, 0xFFFFFF, "Search");
      gfx_round_rect(SCREEN_TOP, 12, 98, 376, 48, 7, 0x242424);
      gfx_print(SCREEN_TOP, 24, 114, FONT_REGULAR, 0xA0A0A0, "Search input not connected yet");
      header(SCREEN_BOTTOM, "Search"); gfx_print(SCREEN_BOTTOM, 12, 58, FONT_SMALL, 0xFFFFFF, "No network requests in this scaffold."); break;
    case PAGE_LIBRARY:
      header(SCREEN_TOP, "Your Library"); gfx_print(SCREEN_TOP, 12, 55, FONT_TITLE, 0xFFFFFF, "Library");
      gfx_print(SCREEN_TOP, 12, 100, FONT_REGULAR, 0xA0A0A0, "History and saved videos will live here.");
      header(SCREEN_BOTTOM, "Library"); gfx_print(SCREEN_BOTTOM, 12, 58, FONT_SMALL, 0xFFFFFF, "No local library yet."); break;
    case PAGE_SETTINGS:
      header(SCREEN_TOP, "Settings"); gfx_print(SCREEN_TOP, 12, 55, FONT_TITLE, 0xFFFFFF, "Playback target");
      gfx_print(SCREEN_TOP, 12, 96, FONT_REGULAR, 0xFFFFFF, "Old Nintendo 3DS first");
      gfx_print(SCREEN_TOP, 12, 124, FONT_SMALL, 0xA0A0A0, "Conservative quality and memory use.");
      header(SCREEN_BOTTOM, "Settings"); gfx_print(SCREEN_BOTTOM, 12, 58, FONT_SMALL, 0xFFFFFF, "Quality settings follow decoder testing."); break;
    default: current_page = PAGE_HOME; break;
  }
  nav(); gfx_print(SCREEN_BOTTOM, 6, 184, FONT_MONO, 0x777777, "EARLY DEVELOPMENT");
}
static void touch_nav(void) {
  int x; if (!hid_touch_down() || hid_touch_y() < 198) return; x = hid_touch_x();
  if (x < 80) current_page = PAGE_HOME; else if (x < 160) current_page = PAGE_SEARCH;
  else if (x < 240) current_page = PAGE_LIBRARY; else current_page = PAGE_SETTINGS;
}
int main(void) {
  while (app_loop()) {
    uint32_t keys = hid_keys_down(); if (keys & KEY_START) break;
    if (keys & KEY_L) current_page = (Page)(((int)current_page + PAGE_COUNT - 1) % PAGE_COUNT);
    if (keys & KEY_R) current_page = (Page)(((int)current_page + 1) % PAGE_COUNT);
    if ((keys & KEY_B) && current_page != PAGE_HOME) current_page = PAGE_HOME;
    touch_nav(); draw();
  }
  return 0;
}