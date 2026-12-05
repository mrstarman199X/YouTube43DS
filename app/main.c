#include <aurora_app.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/*
 * YouTube for AuroraOS.
 * Live catalogue/search/playback are provided through the Invidious API.
 * The playback path deliberately selects separate H.264/MP4 and AAC/MP4
 * adaptive tracks, which are the formats AuroraOS's video engine accepts.
 */
#define VIDEO_MAX 30
#define PAGE_ROWS 3
#define JSON_TOKENS 8192
#define URL_MAX 8192

typedef struct {
  char id[24], title[192], author[96], views[48], duration[24];
  char thumb_url[1024], thumb_path[300];
  GfxImage *thumb;
} VideoItem;

typedef enum { PAGE_HOME, PAGE_SEARCH, PAGE_PLAYER, PAGE_ERROR } Page;
static const char *instances[] = {
  "https://inv.nadeko.net",
  "https://invidious.nerdvpn.de",
  "https://yt.chocolatemoo53.com",
  "https://invidious.tiekoetter.com"
};
static const int instance_count = sizeof(instances) / sizeof(instances[0]);
static char api_host[96] = "";
static VideoItem videos[VIDEO_MAX];
static int video_count = 0, selected = 0, page = PAGE_HOME;
static int search_mode = 0, loading = 0, player_ready = 0, results_loaded = 0;
static int playback_error = 0;
static char search_text[72] = "";
static char status_text[160] = "Connecting to YouTube...";
static char error_text[180] = "";
static VideoTrackUrl video_track, audio_track;
static char video_url[URL_MAX], audio_url[URL_MAX];
static int player_paused = 0;
static GfxImage *thumb_cache[PAGE_ROWS];
static GfxImage *brand_banner = NULL;
static int thumb_page_cache = -1;

static void wait_draw(uint32_t ms) {
  gfx_clear(SCREEN_BOTTOM, 0x101010);
  gfx_print(SCREEN_BOTTOM, 12, 72, FONT_BOLD, 0xFFFFFF, "Connecting...");
  gfx_print(SCREEN_BOTTOM, 12, 100, FONT_SMALL, 0xA0A0A0, "Waiting for Wi-Fi  %lus", (unsigned long)(ms / 1000));
  gfx_present();
}
static void clear_thumbnails(void) {
  int i;
  for (i = 0; i < PAGE_ROWS; ++i) {
    if (thumb_cache[i]) gfx_image_free(thumb_cache[i]);
    thumb_cache[i] = NULL;
  }
  thumb_page_cache = -1;
  for (i = 0; i < VIDEO_MAX; ++i) videos[i].thumb = NULL;
}
static int parse_json(HttpResponse *r, Json *j, JsonTok *tokens) {
  if (!r || r->status != 200 || !r->body) return 0;
  return json_parse(j, r->body, (uint32_t)r->length, tokens, JSON_TOKENS);
}
static void token_text(const Json *j, int obj, const char *key, char *out, uint32_t cap) {
  int t = json_get(j, obj, key);
  if (t >= 0) json_text(j, t, out, cap);
  else if (cap) out[0] = 0;
}
static int api_request(const char *path, HttpResponse **out) {
  int i, start = 0;
  char url[1200];
  *out = NULL;
  for (i = 0; i < instance_count; ++i) {
    if (api_host[0] && strcmp(api_host, instances[i]) == 0) { start = i; break; }
  }
  /* Avoid four serial TLS handshakes on a slow console. Reuse the last
   * working instance and try at most one backup; X lets the user retry. */
  for (i = 0; i < instance_count && i < 2; ++i) {
    int n = (start + i) % instance_count;
    snprintf(url, sizeof(url), "%s%s", instances[n], path);
    *out = http_get(url);
    if (*out && (*out)->status == 200 && (*out)->body && (*out)->length > 2) {
      strncpy(api_host, instances[n], sizeof(api_host) - 1);
      api_host[sizeof(api_host) - 1] = 0;
      return 1;
    }
    if (*out) { http_free(*out); *out = NULL; }
  }
  return 0;
}
static int parse_video_list(HttpResponse *r) {
  Json j;
  JsonTok *tok = (JsonTok *)malloc(sizeof(JsonTok) * JSON_TOKENS);
  int root, i, n;
  if (!tok) return 0;
  if (!parse_json(r, &j, tok)) { free(tok); return 0; }
  root = 0;
  if (tok[root].type != JSON_ARR) { free(tok); return 0; }
  n = (int)json_count(&j, root);
  if (n > VIDEO_MAX) n = VIDEO_MAX;
  video_count = 0;
  for (i = 0; i < n; ++i) {
    int item = json_at(&j, root, (uint32_t)i);
    int th, thumb;
    VideoItem *v = &videos[video_count];
    char tmp[64];
    memset(v, 0, sizeof(*v));
    token_text(&j, item, "type", tmp, sizeof(tmp));
    if (tmp[0] && strcmp(tmp, "video") != 0 && strcmp(tmp, "shortVideo") != 0) continue;
    token_text(&j, item, "videoId", v->id, sizeof(v->id));
    token_text(&j, item, "title", v->title, sizeof(v->title));
    token_text(&j, item, "author", v->author, sizeof(v->author));
    token_text(&j, item, "viewCountText", v->views, sizeof(v->views));
    if (!v->views[0]) {
      char vc[40];
      token_text(&j, item, "viewCount", vc, sizeof(vc));
      if (vc[0]) snprintf(v->views, sizeof(v->views), "%.30s views", vc);
    }
    token_text(&j, item, "lengthSeconds", v->duration, sizeof(v->duration));
    if (v->duration[0]) {
      int sec = atoi(v->duration);
      snprintf(tmp, sizeof(tmp), "%d:%02d", sec / 60, sec % 60);
      strncpy(v->duration, tmp, sizeof(v->duration) - 1);
    }
    th = json_get(&j, item, "videoThumbnails");
    thumb = json_at(&j, th, 0);
    if (thumb >= 0) token_text(&j, thumb, "url", v->thumb_url, sizeof(v->thumb_url));
    if (!v->id[0] || !v->title[0]) continue;
    ++video_count;
  }
  free(tok);
  selected = 0;
  return video_count;
}
static void load_list(int search) {
  HttpResponse *r = NULL;
  char path[256], encoded[160];
  loading = 1;
  playback_error = 0;
  results_loaded = 0;
  clear_thumbnails();
  if (!net_connect()) {
    snprintf(error_text, sizeof(error_text), "%s", net_error());
    loading = 0; page = PAGE_ERROR; return;
  }
  if (search) {
    http_url_encode(encoded, sizeof(encoded), search_text);
    snprintf(path, sizeof(path), "/api/v1/search?q=%s&type=video&sort=relevance&region=US", encoded);
  } else {
    snprintf(path, sizeof(path), "/api/v1/trending?region=US&type=default");
  }
  snprintf(status_text, sizeof(status_text), "Fetching videos...");
  if (!api_request(path, &r)) {
    snprintf(error_text, sizeof(error_text), "No Invidious server answered. Check Wi-Fi and try again.");
    loading = 0; page = PAGE_ERROR; return;
  }
  if (!parse_video_list(r)) {
    snprintf(error_text, sizeof(error_text), "The video service returned no usable results.");
    http_free(r); loading = 0; page = PAGE_ERROR; return;
  }
  http_free(r);
  snprintf(status_text, sizeof(status_text), "%d videos loaded", video_count);
  results_loaded = 1;
  page = search ? PAGE_SEARCH : PAGE_HOME;
  loading = 0;
}
static void load_visible_thumbnails(void) {
  int i, base = (selected / PAGE_ROWS) * PAGE_ROWS;
  if (thumb_page_cache == selected / PAGE_ROWS) return;
  clear_thumbnails();
  for (i = 0; i < PAGE_ROWS && base + i < video_count; ++i) {
    VideoItem *v = &videos[base + i];
    /* Cache by video ID, not by visible row. Reopening a page therefore
     * reuses its thumbnail instead of downloading it again. */
    snprintf(v->thumb_path, sizeof(v->thumb_path), "%s/thumb_%.23s.jpg", app_dir(), v->id);
    {
      FILE *cached = fopen(v->thumb_path, "rb");
      int have_cache = 0;
      if (cached) {
        if (fseek(cached, 0, SEEK_END) == 0 && ftell(cached) > 64)
          have_cache = 1;
        fclose(cached);
      }
      if (!have_cache && v->thumb_url[0])
        (void)http_download(v->thumb_url, v->thumb_path, NULL);
      thumb_cache[i] = gfx_image_load(v->thumb_path);
      v->thumb = thumb_cache[i];
    }
  }
  thumb_page_cache = selected / PAGE_ROWS;
}
static int range_end(const char *s) {
  const char *dash = strrchr(s, '-');
  if (!dash || !dash[1]) return -1;
  return atoi(dash + 1);
}
static int prepare_playback(const char *id) {
  HttpResponse *r = NULL;
  Json j;
  JsonTok *tok = (JsonTok *)malloc(sizeof(JsonTok) * JSON_TOKENS);
  int formats, i, n, best_video = -1, best_audio = -1, best_h = 0, best_ab = 0;
  if (!tok) return 0;
  {
    char path[128];
    snprintf(path, sizeof(path), "/api/v1/videos/%s?region=US", id);
    if (!api_request(path, &r)) { free(tok); snprintf(error_text, sizeof(error_text), "Could not load video details."); return 0; }
  }
  if (!parse_json(r, &j, tok)) { http_free(r); free(tok); snprintf(error_text, sizeof(error_text), "Invalid video information."); return 0; }
  formats = json_get(&j, 0, "adaptiveFormats");
  n = (int)json_count(&j, formats);
  for (i = 0; i < n; ++i) {
    int f = json_at(&j, formats, (uint32_t)i);
    char type[160], resolution[32], index[48], quality[32], bitrate_text[32];
    int h, bitrate;
    token_text(&j, f, "type", type, sizeof(type));
    token_text(&j, f, "resolution", resolution, sizeof(resolution));
    token_text(&j, f, "index", index, sizeof(index));
    h = strchr(resolution, 'x') ? atoi(strchr(resolution, 'x') + 1) : atoi(resolution);
    if (!h) { token_text(&j, f, "qualityLabel", quality, sizeof(quality)); h = atoi(quality); }
    if (strstr(type, "video/mp4") && strstr(type, "avc1") && h <= video_height_limit() && h > best_h && range_end(index) >= 0) {
      best_h = h; best_video = f;
    }
    token_text(&j, f, "bitrate", bitrate_text, sizeof(bitrate_text));
    bitrate = atoi(bitrate_text);
    if (strstr(type, "audio/mp4") && strstr(type, "mp4a") && bitrate > best_ab && range_end(index) >= 0) {
      best_ab = bitrate; best_audio = f;
    }
  }
  if (best_video < 0 || best_audio < 0) {
    snprintf(error_text, sizeof(error_text), "No compatible H.264 + AAC stream was offered for this video.");
    http_free(r); free(tok); return 0;
  }
  {
    int f;
    char tmp[48];
    f = best_video;
    token_text(&j, f, "url", video_url, sizeof(video_url));
    token_text(&j, f, "index", tmp, sizeof(tmp));
    video_track.url = video_url; video_track.headers = NULL;
    video_track.index_end = (uint32_t)range_end(tmp);
    token_text(&j, f, "clen", tmp, sizeof(tmp));
    video_track.size = strtoull(tmp, NULL, 10);
    f = best_audio;
    token_text(&j, f, "url", audio_url, sizeof(audio_url));
    token_text(&j, f, "index", tmp, sizeof(tmp));
    audio_track.url = audio_url; audio_track.headers = NULL;
    audio_track.index_end = (uint32_t)range_end(tmp);
    token_text(&j, f, "clen", tmp, sizeof(tmp));
    audio_track.size = strtoull(tmp, NULL, 10);
  }
  http_free(r); free(tok);
  if (!video_engine_running()) {
    /* Core bring-up can be late on an Old 3DS after Wi-Fi has been busy.
     * Give the OS SMP mailbox one clean retry before reporting a hard failure. */
    if (!video_engine_start() && !video_engine_running())
      (void)video_engine_start();
    if (!video_engine_running()) {
      snprintf(error_text, sizeof(error_text), "Video engine could not start: %.120s", video_error());
      return 0;
    }
  }
  if (!video_open_urls(&video_track, &audio_track)) {
    snprintf(error_text, sizeof(error_text), "Stream could not start: %.130s", video_error()); return 0;
  }
  player_paused = 0; player_ready = 1; page = PAGE_PLAYER;
  return 1;
}
static void draw_header(Screen s, const char *name) {
  gfx_rect(s, 0, 0, gfx_width(s), 30, 0x181818);
  gfx_print(s, 10, 6, FONT_BOLD, 0xFFFFFF, "%s", name);
  if (s == SCREEN_TOP && brand_banner)
    gfx_image_scaled(s, brand_banner, gfx_width(s) - 118, 3, 108, 24);
  gfx_rect(s, 0, 30, gfx_width(s), 2, 0xD92727);
}
static void draw_results(void) {
  int i, base = (selected / PAGE_ROWS) * PAGE_ROWS;
  gfx_clear(SCREEN_TOP, 0x101010);
  draw_header(SCREEN_TOP, search_mode ? "YouTube  /  Search results" : "YouTube  /  Trending");
  for (i = 0; i < PAGE_ROWS && base + i < video_count; ++i) {
    int idx = base + i, y = 38 + i * 66;
    VideoItem *v = &videos[idx];
    if (idx == selected) gfx_round_rect(SCREEN_TOP, 5, y, 390, 62, 5, 0x303030);
    if (v->thumb) gfx_image_scaled(SCREEN_TOP, v->thumb, 10, y + 3, 96, 54);
    else gfx_round_rect(SCREEN_TOP, 10, y + 3, 96, 54, 4, 0x282828);
    gfx_print(SCREEN_TOP, 116, y + 5, FONT_BOLD, 0xFFFFFF, "%.40s", v->title);
    gfx_print(SCREEN_TOP, 116, y + 27, FONT_SMALL, 0xBBBBBB, "%.34s", v->author);
    gfx_print(SCREEN_TOP, 116, y + 44, FONT_SMALL, 0x888888, "%.30s  %s", v->views, v->duration);
  }
  gfx_clear(SCREEN_BOTTOM, 0x101010);
  draw_header(SCREEN_BOTTOM, "Browse videos");
  if (video_count > 0 && selected < video_count) {
    VideoItem *v = &videos[selected];
    gfx_round_rect(SCREEN_BOTTOM, 8, 40, 304, 72, 6, 0x242424);
    gfx_print(SCREEN_BOTTOM, 16, 48, FONT_BOLD, 0xFFFFFF, "%.38s", v->title);
    gfx_print(SCREEN_BOTTOM, 16, 72, FONT_SMALL, 0xBBBBBB, "%.38s", v->author);
    gfx_print(SCREEN_BOTTOM, 16, 91, FONT_SMALL, 0x888888, "%.30s  %s", v->views, v->duration);
  } else {
    gfx_round_rect(SCREEN_BOTTOM, 8, 40, 304, 72, 6, 0x242424);
    gfx_print(SCREEN_BOTTOM, 16, 60, FONT_BOLD, 0xFFFFFF, "%s", search_mode ? "Find something to watch" : "Your YouTube feed");
  }
  gfx_print(SCREEN_BOTTOM, 12, 124, FONT_REGULAR, 0xDDDDDD, "A  Watch selected video");
  gfx_print(SCREEN_BOTTOM, 12, 148, FONT_REGULAR, 0xDDDDDD, "Y  Search   X  Refresh");
  gfx_print(SCREEN_BOTTOM, 12, 174, FONT_SMALL, 0x888888, "UP / DOWN Select   LEFT / RIGHT Pages");
  gfx_rect(SCREEN_BOTTOM, 0, 202, 320, 38, 0x181818);
  gfx_print(SCREEN_BOTTOM, 12, 214, FONT_SMALL, 0xFFFFFF, "HOME                 SEARCH");
  gfx_rect(SCREEN_BOTTOM, search_mode ? 162 : 8, 235, 148, 3, 0xD92727);
  gfx_print(SCREEN_BOTTOM, 10, 187, FONT_MONO, 0x777777, "Wi-Fi: %s", api_host[0] ? "connected" : "ready");
}
static void draw_keyboard(void) {
  static const char *rows[] = { "1234567890", "QWERTYUIOP", "ASDFGHJKL", "ZXCVBNM" };
  int r, c, x, y;
  gfx_clear(SCREEN_BOTTOM, 0x101010);
  draw_header(SCREEN_BOTTOM, "Search YouTube");
  gfx_round_rect(SCREEN_BOTTOM, 8, 38, 304, 30, 5, 0x303030);
  gfx_print(SCREEN_BOTTOM, 15, 46, FONT_REGULAR, 0xFFFFFF, "%.36s", search_text);
  for (r = 0; r < 4; ++r) {
    int len = (int)strlen(rows[r]), keyw = r == 3 ? 39 : 29;
    int total = len * keyw + (len - 1) * 2;
    x = (320 - total) / 2; y = 76 + r * 31;
    for (c = 0; c < len; ++c) {
      gfx_round_rect(SCREEN_BOTTOM, x + c * (keyw + 2), y, keyw, 26, 3, 0x292929);
      gfx_print(SCREEN_BOTTOM, x + c * (keyw + 2) + 8, y + 7, FONT_SMALL, 0xFFFFFF, "%c", rows[r][c]);
    }
  }
  gfx_round_rect(SCREEN_BOTTOM, 8, 204, 88, 28, 4, 0x303030);
  gfx_round_rect(SCREEN_BOTTOM, 104, 204, 104, 28, 4, 0x303030);
  gfx_round_rect(SCREEN_BOTTOM, 216, 204, 96, 28, 4, 0xB82020);
  gfx_print(SCREEN_BOTTOM, 20, 212, FONT_SMALL, 0xFFFFFF, "SPACE");
  gfx_print(SCREEN_BOTTOM, 124, 212, FONT_SMALL, 0xFFFFFF, "DELETE");
  gfx_print(SCREEN_BOTTOM, 244, 212, FONT_BOLD, 0xFFFFFF, "SEARCH");
}
static void draw_player_controls(void) {
  VideoStats st;
  video_stats(&st);
  gfx_clear(SCREEN_BOTTOM, 0x101010);
  draw_header(SCREEN_BOTTOM, "YouTube  /  Now playing");
  gfx_print(SCREEN_BOTTOM, 12, 48, FONT_BOLD, 0xFFFFFF, "%.38s", videos[selected].title);
  gfx_print(SCREEN_BOTTOM, 12, 76, FONT_SMALL, 0xAAAAAA, "%.38s", videos[selected].author);
  gfx_round_rect(SCREEN_BOTTOM, 10, 112, 300, 38, 5, 0x303030);
  gfx_print(SCREEN_BOTTOM, 20, 123, FONT_BOLD, 0xFFFFFF, "%s", player_paused ? "A  Resume" : "A  Pause");
  gfx_print(SCREEN_BOTTOM, 12, 166, FONT_SMALL, 0xBBBBBB, "L / R  Seek 10 seconds");
  gfx_print(SCREEN_BOTTOM, 12, 190, FONT_SMALL, 0xBBBBBB, "B  Back to videos");
  gfx_print(SCREEN_BOTTOM, 12, 218, FONT_MONO, 0x888888, "%ld / %ld sec  %s",
    (long)(st.clock_ms / 1000), (long)(st.buffered_ms / 1000),
    st.buffering ? "BUFFERING" : (st.playing ? "PLAYING" : "WAITING"));
}
static void draw_error(void) {
  gfx_clear(SCREEN_TOP, 0x101010); draw_header(SCREEN_TOP, "YouTube");
  gfx_print(SCREEN_TOP, 12, 58, FONT_TITLE, 0xFFFFFF,
            playback_error ? "Video playback failed" : "Couldn't load videos");
  gfx_print(SCREEN_TOP, 12, 102, FONT_REGULAR, 0xFF7777, "%.48s", error_text);
  gfx_clear(SCREEN_BOTTOM, 0x101010);
  draw_header(SCREEN_BOTTOM, playback_error ? "Playback" : "Connection");
  if (playback_error) {
    gfx_print(SCREEN_BOTTOM, 12, 58, FONT_REGULAR, 0xFFFFFF, "A  Try this video again");
    gfx_print(SCREEN_BOTTOM, 12, 88, FONT_SMALL, 0xAAAAAA, "B  Return to videos");
  } else {
    gfx_print(SCREEN_BOTTOM, 12, 58, FONT_REGULAR, 0xFFFFFF, "X  Retry connection");
    gfx_print(SCREEN_BOTTOM, 12, 88, FONT_SMALL, 0xAAAAAA, "B  Back");
  }
}
static void keyboard_touch(void) {
  static const char *rows[] = { "1234567890", "QWERTYUIOP", "ASDFGHJKL", "ZXCVBNM" };
  int x = hid_touch_x(), y = hid_touch_y(), r, c, len, keyw, start;
  if (!hid_touch_down()) return;
  if (y >= 204) {
    if (x < 100) { size_t n = strlen(search_text); if (n < sizeof(search_text)-2) strcat(search_text, " "); }
    else if (x < 212) { size_t n = strlen(search_text); if (n) search_text[n-1] = 0; }
    else if (search_text[0]) {
      gfx_clear(SCREEN_TOP, 0x101010);
      draw_header(SCREEN_TOP, "YouTube");
      gfx_print(SCREEN_TOP, 12, 58, FONT_TITLE, 0xFFFFFF, "Searching YouTube...");
      gfx_print(SCREEN_TOP, 12, 100, FONT_REGULAR, 0xBBBBBB, "%.48s", search_text);
      gfx_present();
      load_list(1);
    }
    return;
  }
  if (y < 76) return;
  r = (y - 76) / 31;
  if (r < 0 || r > 3) return;
  len = (int)strlen(rows[r]); keyw = r == 3 ? 39 : 29;
  start = (320 - (len * keyw + (len - 1) * 2)) / 2;
  c = (x - start) / (keyw + 2);
  if (c >= 0 && c < len && x >= start && x < start + len * (keyw + 2)) {
    size_t n = strlen(search_text);
    if (n < sizeof(search_text) - 2) { search_text[n] = rows[r][c]; search_text[n+1] = 0; }
  }
}
static void watch_selected(void) {
  snprintf(error_text, sizeof(error_text), "Loading video...");
  loading = 1;
  if (!prepare_playback(videos[selected].id)) {
    loading = 0; playback_error = 1; page = PAGE_ERROR;
    return;
  }
  playback_error = 0;
  loading = 0;
}
int main(void) {

  net_on_wait(wait_draw);
  {
    char banner_path[320];
    snprintf(banner_path, sizeof(banner_path), "%s/banner.png", app_dir());
    brand_banner = gfx_image_load(banner_path);
  }
  gfx_clear(SCREEN_TOP, 0x101010); gfx_clear(SCREEN_BOTTOM, 0x101010);
  draw_header(SCREEN_TOP, "YouTube");
  gfx_print(SCREEN_TOP, 12, 62, FONT_TITLE, 0xFFFFFF, "Real videos. Not placeholders.");
  gfx_print(SCREEN_BOTTOM, 12, 64, FONT_REGULAR, 0xFFFFFF, "Loading YouTube trending...");
  gfx_present();
  load_list(0);
  while (app_loop()) {
    uint32_t keys = hid_keys_down();
    if (page == PAGE_PLAYER) {
      if (keys & KEY_A) { player_paused = !player_paused; video_pause(player_paused); }
      if (keys & KEY_L) { VideoStats st; video_stats(&st); video_seek(st.clock_ms > 10000 ? st.clock_ms - 10000 : 0); }
      if (keys & KEY_R) { VideoStats st; video_stats(&st); video_seek(st.clock_ms + 10000); }
      if (keys & KEY_B) { video_close(); page = search_mode ? PAGE_SEARCH : PAGE_HOME; player_ready = 0; }
      if (player_ready && !video_pump() && video_error()[0]) {
        snprintf(error_text, sizeof(error_text), "Playback stopped: %.130s", video_error());
        video_close(); player_ready = 0; playback_error = 1; page = PAGE_ERROR;
        draw_error(); continue;
      }
      draw_player_controls();
      continue; /* The decoder owns the top screen while playing. */
    }
    if (page == PAGE_SEARCH) {
      if (keys & KEY_B) { page = PAGE_HOME; search_mode = 0; load_list(0); }
      if (keys & KEY_X) { if (search_text[0]) { load_list(1); } }
      if (results_loaded) {
        if ((keys & KEY_UP) && selected > 0) --selected;
        if ((keys & KEY_DOWN) && selected + 1 < video_count) ++selected;
        if ((keys & KEY_LEFT) && selected >= PAGE_ROWS) selected -= PAGE_ROWS;
        if ((keys & KEY_RIGHT) && selected + PAGE_ROWS < video_count) selected += PAGE_ROWS;
        if ((keys & KEY_A) && video_count > 0) watch_selected();
      }
      keyboard_touch();
      if (!results_loaded) {
        gfx_clear(SCREEN_TOP, 0x101010); draw_header(SCREEN_TOP, "YouTube");
        gfx_print(SCREEN_TOP, 12, 58, FONT_TITLE, 0xFFFFFF, "Search videos");
        gfx_print(SCREEN_TOP, 12, 102, FONT_REGULAR, 0xBBBBBB, "Type on the touchscreen.");
      } else draw_results();
      draw_keyboard();
      if (results_loaded && thumb_page_cache != selected / PAGE_ROWS) {
        gfx_present();
        load_visible_thumbnails();
      }
      continue;
    }
    if (page == PAGE_ERROR) {
      if (playback_error && (keys & KEY_A)) {
        playback_error = 0;
        watch_selected();
      }
      if (!playback_error && (keys & KEY_X)) load_list(search_mode);
      if (keys & KEY_B) {
        playback_error = 0;
        if (!video_count) load_list(0);
        page = search_mode ? PAGE_SEARCH : PAGE_HOME;
      }
      draw_error(); continue;
    }
    if (keys & KEY_Y || (hid_touch_down() && hid_touch_y() >= 202 && hid_touch_x() >= 160)) { search_mode = 1; page = PAGE_SEARCH; search_text[0] = 0; results_loaded = 0; }
    if (keys & KEY_X) load_list(0);
    if (keys & KEY_UP && selected > 0) --selected;
    if (keys & KEY_DOWN && selected + 1 < video_count) ++selected;
    if (keys & KEY_LEFT && selected >= PAGE_ROWS) selected -= PAGE_ROWS;
    if (keys & KEY_RIGHT && selected + PAGE_ROWS < video_count) selected += PAGE_ROWS;
    if ((keys & KEY_A) && video_count > 0) watch_selected();
    draw_results();
    if (results_loaded && thumb_page_cache != selected / PAGE_ROWS) {
      gfx_present();
      load_visible_thumbnails();
    }
  }
  if (player_ready) video_close();
  video_engine_stop();
  clear_thumbnails();
  if (brand_banner) gfx_image_free(brand_banner);
  return 0;
}
