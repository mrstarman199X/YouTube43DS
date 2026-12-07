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
#define SUB_MAX 32
#define JSON_TOKENS 8192
#define URL_MAX 8192

typedef struct {
  char id[24], channel_id[64], title[192], author[96], views[48], duration[24];
  char thumb_url[1024], thumb_path[300];
  GfxImage *thumb;
} VideoItem;

typedef enum { PAGE_HOME, PAGE_SEARCH, PAGE_SUBSCRIPTIONS, PAGE_PLAYER, PAGE_ERROR } Page;
typedef struct { char id[64], name[96]; } Subscription;
static const char *instances[] = {
  "https://inv.nadeko.net",
  "https://invidious.nerdvpn.de",
  "https://yt.chocolatemoo53.com",
  "https://invidious.tiekoetter.com"
};
static const int instance_count = sizeof(instances) / sizeof(instances[0]);
static char api_host[96] = "";
static uint32_t instance_retry_at[4] = {0, 0, 0, 0};
static VideoItem videos[VIDEO_MAX];
static int video_count = 0, selected = 0, page = PAGE_HOME;
/* Keep the network stack alive between browsing actions. net_connect() can
 * perform a costly Wi-Fi wait, so only initialize on first use or recovery. */
static int network_connected = 0;
static Subscription subscriptions[SUB_MAX];
static int subscription_count = 0, subscription_selected = 0;
static char channel_feed_id[64] = "";
static int search_mode = 0, loading = 0, player_ready = 0, results_loaded = 0;
static int playback_error = 0;
static char search_text[72] = "";
static char error_text[180] = "";
static char profile_name[40] = "Local profile";
static int profile_editing = 0;
static VideoTrackUrl video_track, audio_track;
static char video_url[URL_MAX], audio_url[URL_MAX];
static int player_paused = 0;
static GfxImage *thumb_cache[PAGE_ROWS];
static int thumb_page_cache = -1;
static int thumb_next = 0;

static int ensure_network(void) {
  if (network_connected) return 1;
  if (!net_connect()) return 0;
  network_connected = 1;
  return 1;
}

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
  thumb_next = 0;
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

/* Search YouTube's own MWEB Innertube endpoint first. Invidious search
 * omits some YouTube catalogue surfaces and can return a narrower set of
 * results; FourthTube uses this same MWEB client family. */
static void token_object_text(const Json *j, int obj, char *out, uint32_t cap) {
  int t, runs, i, n;
  uint32_t used = 0;
  if (!cap) return;
  out[0] = 0;
  if (obj < 0) return;
  t = json_get(j, obj, "simpleText");
  if (t >= 0) { json_text(j, t, out, cap); return; }
  runs = json_get(j, obj, "runs");
  n = (int)json_count(j, runs);
  for (i = 0; i < n && used + 1 < cap; ++i) {
    char part[256];
    int run = json_at(j, runs, (uint32_t)i);
    token_text(j, run, "text", part, sizeof(part));
    if (part[0]) {
      size_t take = strlen(part);
      if (take > cap - used - 1) take = cap - used - 1;
      memcpy(out + used, part, take);
      used += (uint32_t)take;
      out[used] = 0;
    }
  }
}

static int parse_innertube_result_item(const Json *j, int item) {
  static const char *const kinds[] = {
    "videoRenderer", "compactVideoRenderer", "videoWithContextRenderer",
    "gridVideoRenderer", "movieRenderer", "compactMovieRenderer",
    "gridMovieRenderer", "episodeRenderer", "verticalMovieRenderer"
  };
  int renderer = -1, i, t, endpoint, watch, thumbs, thumb_count, thumb;
  VideoItem *v;
  if (item < 0 || video_count >= VIDEO_MAX) return 0;
  for (i = 0; i < (int)(sizeof(kinds) / sizeof(kinds[0])); ++i) {
    renderer = json_get(j, item, kinds[i]);
    if (renderer >= 0) break;
  }
  if (renderer < 0) {
    /* Search responses wrap the same video/movie/episode renderers in
     * different containers depending on client and result category. */
    static const char *const wrappers[] = {
      "richItemRenderer", "cardRenderer", "videoCardRenderer",
      "lockupViewModel"
    };
    for (int w = 0; w < (int)(sizeof(wrappers) / sizeof(wrappers[0])) && renderer < 0; ++w) {
      int wrapper = json_get(j, item, wrappers[w]);
      static const char *const children[] = { "content", "contents", "metadata" };
      for (int c = 0; c < (int)(sizeof(children) / sizeof(children[0])) && renderer < 0; ++c) {
        int child = json_get(j, wrapper, children[c]);
        for (i = 0; i < (int)(sizeof(kinds) / sizeof(kinds[0])); ++i) {
          renderer = json_get(j, child, kinds[i]);
          if (renderer >= 0) break;
        }
      }
      if (renderer < 0 && wrapper >= 0) {
        for (i = 0; i < (int)(sizeof(kinds) / sizeof(kinds[0])); ++i) {
          renderer = json_get(j, wrapper, kinds[i]);
          if (renderer >= 0) break;
        }
      }
    }
  }
  if (renderer < 0) return 0;
  v = &videos[video_count];
  memset(v, 0, sizeof(*v));
  token_text(j, renderer, "videoId", v->id, sizeof(v->id));
  if (!v->id[0]) token_text(j, renderer, "contentId", v->id, sizeof(v->id));
  if (!v->id[0]) {
    endpoint = json_get(j, renderer, "navigationEndpoint");
    watch = json_get(j, endpoint, "watchEndpoint");
    token_text(j, watch, "videoId", v->id, sizeof(v->id));
    if (!v->id[0]) {
      int command = json_get(j, endpoint, "innertubeCommand");
      watch = json_get(j, command, "watchEndpoint");
      token_text(j, watch, "videoId", v->id, sizeof(v->id));
    }
  }
  t = json_get(j, renderer, "title");
  token_object_text(j, t, v->title, sizeof(v->title));
  if (!v->title[0]) {
    t = json_get(j, renderer, "headline");
    token_object_text(j, t, v->title, sizeof(v->title));
  }
  t = json_get(j, renderer, "shortBylineText");
  if (t < 0) t = json_get(j, renderer, "ownerText");
  if (t < 0) t = json_get(j, renderer, "longBylineText");
  token_object_text(j, t, v->author, sizeof(v->author));
  t = json_get(j, renderer, "shortViewCountText");
  if (t < 0) t = json_get(j, renderer, "viewCountText");
  token_object_text(j, t, v->views, sizeof(v->views));
  t = json_get(j, renderer, "lengthText");
  token_object_text(j, t, v->duration, sizeof(v->duration));
  thumbs = json_get(j, renderer, "thumbnail");
  thumbs = json_get(j, thumbs, "thumbnails");
  thumb_count = (int)json_count(j, thumbs);
  if (thumb_count > 0) {
    thumb = json_at(j, thumbs, (uint32_t)(thumb_count - 1));
    token_text(j, thumb, "url", v->thumb_url, sizeof(v->thumb_url));
  }
  t = json_get(j, renderer, "ownerText");
  if (t < 0) t = json_get(j, renderer, "shortBylineText");
  if (t >= 0) {
    int runs = json_get(j, t, "runs");
    int first = json_at(j, runs, 0);
    int nav = json_get(j, first, "navigationEndpoint");
    int browse = json_get(j, nav, "browseEndpoint");
    token_text(j, browse, "browseId", v->channel_id, sizeof(v->channel_id));
  }
  if (!v->id[0] || !v->title[0]) return 0;
  ++video_count;
  return 1;
}
static int parse_innertube_search(HttpResponse *r) {
  Json j;
  JsonTok *tok = (JsonTok *)malloc(sizeof(JsonTok) * JSON_TOKENS);
  int sections, count, i, added = 0;
  if (!tok) return 0;
  if (!parse_json(r, &j, tok)) { free(tok); return 0; }
  sections = json_get(&j, 0, "contents");
  sections = json_get(&j, sections, "sectionListRenderer");
  sections = json_get(&j, sections, "contents");
  if (sections < 0) {
    int two = json_get(&j, 0, "contents");
    two = json_get(&j, two, "twoColumnSearchResultsRenderer");
    two = json_get(&j, two, "primaryContents");
    two = json_get(&j, two, "sectionListRenderer");
    sections = json_get(&j, two, "contents");
  }
  /* MWEB and newer YouTube responses may put search results inside a
   * tabbedSearchResultsRenderer instead of the legacy sectionList root. */
  if (sections < 0) {
    int contents = json_get(&j, 0, "contents");
    int tabbed = json_get(&j, contents, "tabbedSearchResultsRenderer");
    int tabs = json_get(&j, tabbed, "tabs");
    int tab = json_at(&j, tabs, 0);
    int tab_renderer = json_get(&j, tab, "tabRenderer");
    int content = json_get(&j, tab_renderer, "content");
    int section_list = json_get(&j, content, "sectionListRenderer");
    sections = json_get(&j, section_list, "contents");
  }
  count = (int)json_count(&j, sections);
  video_count = 0;
  for (i = 0; i < count && video_count < VIDEO_MAX; ++i) {
    int section = json_at(&j, sections, (uint32_t)i);
    int items = json_get(&j, section, "itemSectionRenderer");
    int grid = json_get(&j, section, "gridShelfViewModel");
    int cards = json_get(&j, section, "horizontalCardListRenderer");
    int n, k;
    if (items >= 0) {
      items = json_get(&j, items, "contents");
      n = (int)json_count(&j, items);
      for (k = 0; k < n && video_count < VIDEO_MAX; ++k)
        added += parse_innertube_result_item(&j, json_at(&j, items, (uint32_t)k));
    }
    if (grid >= 0) {
      int grid_items = json_get(&j, grid, "items");
      n = (int)json_count(&j, grid_items);
      for (k = 0; k < n && video_count < VIDEO_MAX; ++k)
        added += parse_innertube_result_item(&j, json_at(&j, grid_items, (uint32_t)k));
    }
    if (cards >= 0) {
      int card_items = json_get(&j, cards, "cards");
      n = (int)json_count(&j, card_items);
      for (k = 0; k < n && video_count < VIDEO_MAX; ++k)
        added += parse_innertube_result_item(&j, json_at(&j, card_items, (uint32_t)k));
    }
    /* Some MWEB responses put a renderer directly in the section. */
    if (items < 0 && grid < 0 && cards < 0)
      added += parse_innertube_result_item(&j, section);
  }
  free(tok);
  selected = 0;
  return added;
}

static int youtube_search(const char *query) {
  static const char endpoint[] = "https://m.youtube.com/youtubei/v1/search?key=AIzaSyAO_FJ2SlqU8Q4STEHLGCilw_Y9_11qcW8&prettyPrint=false";
  static const char prefix[] = "{\"context\":{\"client\":{\"hl\":\"en\",\"gl\":\"US\",\"clientName\":\"MWEB\",\"clientVersion\":\"2.20241202.07.00\"}},\"query\":\"";
  char body[640];
  size_t used = sizeof(prefix) - 1, i;
  HttpResponse *r;
  memcpy(body, prefix, used);
  for (i = 0; query[i] && used + 8 < sizeof(body) - 3; ++i) {
    unsigned char c = (unsigned char)query[i];
    if (c == '"' || c == '\\\\') { body[used++] = '\\\\'; body[used++] = (char)c; }
    else if (c < 0x20) continue;
    else body[used++] = (char)c;
  }
  body[used++] = '"'; body[used++] = '}';
  body[used] = 0;
  r = http_post(endpoint, "application/json", body, used);
  if (!r) return 0;
  i = (size_t)parse_innertube_search(r);
  http_free(r);
  return (int)i;
}

static int api_request(const char *path, HttpResponse **out) {
  int i, start = 0, attempted = 0;
  uint32_t now = sys_millis();
  char url[1200];
  *out = NULL;
  for (i = 0; i < instance_count; ++i) {
    if (api_host[0] && strcmp(api_host, instances[i]) == 0) { start = i; break; }
  }
  /* Remember dead or slow instances for one minute. The working server is
   * always tried first; failed servers are only retried after their cooldown. */
  /* Avoid serially waiting on every public instance for every action.
   * Try the last known-good host first, then at most one alternate; failed
   * hosts enter cooldown and later requests can rotate to another candidate. */
  for (i = 0; i < instance_count && attempted < 2; ++i) {
    int n = (start + i) % instance_count;
    if (instance_retry_at[n] && (int32_t)(now - instance_retry_at[n]) < 0)
      continue;
    ++attempted;
    snprintf(url, sizeof(url), "%s%s", instances[n], path);
    *out = http_get(url);
    if (*out && (*out)->status == 200 && (*out)->body && (*out)->length > 2) {
      instance_retry_at[n] = 0;
      strncpy(api_host, instances[n], sizeof(api_host) - 1);
      api_host[sizeof(api_host) - 1] = 0;
      return 1;
    }
    if (*out) { http_free(*out); *out = NULL; }
    instance_retry_at[n] = now + 60000u;
  }
  if (!attempted) {
    /* Every known instance is cooling down: make one fresh attempt rather
     * than leaving the app unable to recover until the timer expires. */
    int n = start;
    snprintf(url, sizeof(url), "%s%s", instances[n], path);
    *out = http_get(url);
    if (*out && (*out)->status == 200 && (*out)->body && (*out)->length > 2) {
      instance_retry_at[n] = 0;
      strncpy(api_host, instances[n], sizeof(api_host) - 1);
      api_host[sizeof(api_host) - 1] = 0;
      return 1;
    }
    if (*out) { http_free(*out); *out = NULL; }
    instance_retry_at[n] = now + 60000u;
  }
  return 0;
}

static void draw_header(Screen s, const char *name);
static int parse_video_list(HttpResponse *r);

static void load_local_account(void) {
  char path[320], line[192];
  FILE *f;
  snprintf(path, sizeof(path), "%s/profile.txt", app_dir());
  f = fopen(path, "r");
  if (f) {
    if (fgets(line, sizeof(line), f)) {
      line[strcspn(line, "\r\n")] = 0;
      if (line[0]) snprintf(profile_name, sizeof(profile_name), "%.39s", line);
    }
    fclose(f);
  }
  snprintf(path, sizeof(path), "%s/subscriptions.txt", app_dir());
  f = fopen(path, "r");
  if (!f) return;
  subscription_count = 0;
  while (subscription_count < SUB_MAX && fgets(line, sizeof(line), f)) {
    char *sep = strchr(line, '|');
    if (!sep) continue;
    *sep++ = 0;
    sep[strcspn(sep, "\r\n")] = 0;
    if (!line[0] || !sep[0]) continue;
    snprintf(subscriptions[subscription_count].id, sizeof(subscriptions[subscription_count].id), "%.63s", line);
    snprintf(subscriptions[subscription_count].name, sizeof(subscriptions[subscription_count].name), "%.95s", sep);
    ++subscription_count;
  }
  fclose(f);
}
static void save_local_account(void) {
  char path[320];
  FILE *f;
  snprintf(path, sizeof(path), "%s/profile.txt", app_dir());
  f = fopen(path, "w");
  if (f) { fprintf(f, "%.39s\n", profile_name); fclose(f); }
  snprintf(path, sizeof(path), "%s/subscriptions.txt", app_dir());
  f = fopen(path, "w");
  if (!f) return;
  for (int i = 0; i < subscription_count; ++i)
    fprintf(f, "%.63s|%.95s\n", subscriptions[i].id, subscriptions[i].name);
  fclose(f);
}
static int subscription_index(const char *id) {
  for (int i = 0; i < subscription_count; ++i)
    if (!strcmp(subscriptions[i].id, id)) return i;
  return -1;
}
static void toggle_subscription(void) {
  VideoItem *v;
  int at;
  if (!video_count || selected >= video_count) return;
  v = &videos[selected];
  if (!v->channel_id[0]) {
    snprintf(error_text, sizeof(error_text), "This video did not include a channel ID.");
    return;
  }
  at = subscription_index(v->channel_id);
  if (at >= 0) {
    for (int i = at; i + 1 < subscription_count; ++i)
      subscriptions[i] = subscriptions[i + 1];
    --subscription_count;
  } else if (subscription_count < SUB_MAX) {
    snprintf(subscriptions[subscription_count].id, sizeof(subscriptions[subscription_count].id), "%.63s", v->channel_id);
    snprintf(subscriptions[subscription_count].name, sizeof(subscriptions[subscription_count].name), "%.95s", v->author);
    ++subscription_count;
  } else {
    snprintf(error_text, sizeof(error_text), "Subscription list is full.");
    return;
  }
  save_local_account();
}
static void load_channel_feed(const char *id) {
  HttpResponse *r = NULL;
  char path[192];
  loading = 1;
  results_loaded = 0;
  clear_thumbnails();
  if (!ensure_network()) {
    snprintf(error_text, sizeof(error_text), "%s", net_error());
    loading = 0; page = PAGE_ERROR; return;
  }
  snprintf(path, sizeof(path), "/api/v1/channels/%.63s/videos?sort_by=newest", id);
  if (!api_request(path, &r) || !parse_video_list(r)) {
    if (r) http_free(r);
    snprintf(error_text, sizeof(error_text), "Could not load this channel.");
    loading = 0; page = PAGE_ERROR; return;
  }
  http_free(r);
  snprintf(channel_feed_id, sizeof(channel_feed_id), "%.63s", id);
  results_loaded = 1;
  search_mode = 0;
  page = PAGE_HOME;
  loading = 0;
}
static void draw_subscriptions(void) {
  int base = (subscription_selected / PAGE_ROWS) * PAGE_ROWS;
  gfx_clear(SCREEN_TOP, 0x101010);
  draw_header(SCREEN_TOP, "Subscriptions");
  for (int i = 0; i < PAGE_ROWS && base + i < subscription_count; ++i) {
    int idx = base + i, y = 40 + i * 62;
    if (idx == subscription_selected) gfx_round_rect(SCREEN_TOP, 5, y, 390, 56, 5, 0x303030);
    gfx_print(SCREEN_TOP, 16, y + 9, FONT_BOLD, 0xFFFFFF, "%.44s", subscriptions[idx].name);
    gfx_print(SCREEN_TOP, 16, y + 31, FONT_SMALL, 0x888888, "%.42s", subscriptions[idx].id);
  }
  gfx_clear(SCREEN_BOTTOM, 0x101010);
  draw_header(SCREEN_BOTTOM, "Your channels");
  gfx_print(SCREEN_BOTTOM, 12, 48, FONT_REGULAR, 0xFFFFFF, "Profile: %.28s", profile_name);
  gfx_print(SCREEN_BOTTOM, 12, 70, FONT_SMALL, 0xAAAAAA, "%d subscriptions", subscription_count);
  gfx_print(SCREEN_BOTTOM, 12, 100, FONT_REGULAR, 0xDDDDDD, "A  Open channel");
  gfx_print(SCREEN_BOTTOM, 12, 128, FONT_REGULAR, 0xDDDDDD, "X  Unsubscribe");
  gfx_print(SCREEN_BOTTOM, 12, 164, FONT_SMALL, 0x888888, "Y  Edit profile name");
  gfx_print(SCREEN_BOTTOM, 12, 190, FONT_SMALL, 0x888888, "B  Back to YouTube");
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
    token_text(&j, item, "authorId", v->channel_id, sizeof(v->channel_id));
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
    /* Use YouTube's MWEB search catalogue first so movie/TV uploads and
     * ordinary long-form videos are not lost behind an instance's narrower
     * Invidious index. Fall back to the multi-instance Invidious path. */
    if (!youtube_search(search_text)) {
      http_url_encode(encoded, sizeof(encoded), search_text);
      snprintf(path, sizeof(path), "/api/v1/search?q=%s&type=video&sort=relevance&region=US", encoded);
      if (!api_request(path, &r)) {
        snprintf(error_text, sizeof(error_text), "YouTube search and all fallback servers failed.");
        loading = 0; page = PAGE_ERROR; return;
      }
      if (!parse_video_list(r)) {
        snprintf(error_text, sizeof(error_text), "Neither YouTube nor the fallback service returned usable results.");
        http_free(r); loading = 0; page = PAGE_ERROR; return;
      }
      http_free(r);
    }
  } else {
    snprintf(path, sizeof(path), "/api/v1/trending?region=US&type=default");
    if (!api_request(path, &r)) {
      snprintf(error_text, sizeof(error_text), "No Invidious server answered. Check Wi-Fi and try again.");
      loading = 0; page = PAGE_ERROR; return;
    }
    if (!parse_video_list(r)) {
      snprintf(error_text, sizeof(error_text), "The video service returned no usable results.");
      http_free(r); loading = 0; page = PAGE_ERROR; return;
    }
    http_free(r);
  }
  results_loaded = 1;
  channel_feed_id[0] = 0;
  page = search ? PAGE_SEARCH : PAGE_HOME;
  loading = 0;
}
static void load_visible_thumbnails(void) {
  int i, base = (selected / PAGE_ROWS) * PAGE_ROWS;
  int page_index = selected / PAGE_ROWS;
  if (thumb_page_cache != page_index) {
    clear_thumbnails();
    thumb_page_cache = page_index;
  }
  if (thumb_next >= PAGE_ROWS) return;
  if (base + thumb_next >= video_count) { thumb_next = PAGE_ROWS; return; }
  i = thumb_next++;
  {
    VideoItem *v = &videos[base + i];
    /* Load one thumbnail per app-loop pass so a page of images cannot hold
     * up every other control and screen update at once. */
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
}
static int range_end(const char *s) {
  const char *dash = strrchr(s, '-');
  if (!dash || !dash[1]) return -1;
  return atoi(dash + 1);
}

/* Direct MWEB player fallback. This keeps playback from depending on a
 * single Invidious instance, while still selecting only Old-3DS-playable
 * H.264/AAC MP4 tracks with a usable fMP4 index. */
static int prepare_direct_tracks(const char *id) {
  static const char endpoint[] = "https://m.youtube.com/youtubei/v1/player?key=AIzaSyAO_FJ2SlqU8Q4STEHLGCilw_Y9_11qcW8&prettyPrint=false";
  char body[320];
  HttpResponse *r;
  Json j;
  JsonTok *tok = (JsonTok *)malloc(sizeof(JsonTok) * JSON_TOKENS);
  int streaming, formats, n, i, best_video = -1, best_audio = -1;
  int best_h = 0, best_ab = 0, video_index_end = -1, audio_index_end = -1;
  uint64_t video_size = 0, audio_size = 0;
  if (!tok) return 0;
  snprintf(body, sizeof(body),
    "{\"context\":{\"client\":{\"hl\":\"en\",\"gl\":\"US\",\"clientName\":\"MWEB\",\"clientVersion\":\"2.20241202.07.00\"}},\"videoId\":\"%.24s\"}", id);
  r = http_post(endpoint, "application/json", body, strlen(body));
  if (!r || !parse_json(r, &j, tok)) {
    if (r) http_free(r);
    free(tok);
    return 0;
  }
  streaming = json_get(&j, 0, "streamingData");
  formats = json_get(&j, streaming, "adaptiveFormats");
  n = (int)json_count(&j, formats);
  for (i = 0; i < n; ++i) {
    int f = json_at(&j, formats, (uint32_t)i);
    int range = json_get(&j, f, "indexRange");
    int end_token = json_get(&j, range, "end");
    int height_token = json_get(&j, f, "height");
    int bitrate_token = json_get(&j, f, "bitrate");
    int height = json_int(&j, height_token, 0);
    int bitrate = json_int(&j, bitrate_token, 0);
    int index_end = json_int(&j, end_token, -1);
    char type[160], url[URL_MAX], length_text[48];
    uint64_t length;
    token_text(&j, f, "mimeType", type, sizeof(type));
    token_text(&j, f, "url", url, sizeof(url));
    token_text(&j, f, "contentLength", length_text, sizeof(length_text));
    length = strtoull(length_text, NULL, 10);
    if (!url[0] || index_end < 0 || !length || length <= (uint64_t)index_end + 1u || length > 0xFFFFFFFFu)
      continue;
    if (strstr(type, "video/mp4") && strstr(type, "avc1") &&
        height > best_h && height <= video_height_limit()) {
      best_h = height;
      best_video = f;
      video_index_end = index_end;
      video_size = length;
    } else if (strstr(type, "audio/mp4") && strstr(type, "mp4a") &&
               bitrate > best_ab) {
      best_ab = bitrate;
      best_audio = f;
      audio_index_end = index_end;
      audio_size = length;
    }
  }
  if (best_video < 0 || best_audio < 0) {
    http_free(r); free(tok); return 0;
  }
  token_text(&j, best_video, "url", video_url, sizeof(video_url));
  token_text(&j, best_audio, "url", audio_url, sizeof(audio_url));
  video_track.url = video_url;
  video_track.headers = NULL;
  video_track.index_end = (uint32_t)video_index_end;
  video_track.size = video_size;
  audio_track.url = audio_url;
  audio_track.headers = NULL;
  audio_track.index_end = (uint32_t)audio_index_end;
  audio_track.size = audio_size;
  http_free(r);
  free(tok);
  return video_url[0] && audio_url[0];
}
static int open_prepared_tracks(void) {
  if (!video_engine_running()) {
    static const uint32_t retry_wait_ms[] = {0u, 200u, 500u};
    int started = 0;
    for (int attempt = 0; attempt < 3 && !started; ++attempt) {
      if (retry_wait_ms[attempt]) {
        uint32_t until = sys_millis() + retry_wait_ms[attempt];
        while ((int32_t)(sys_millis() - until) < 0) { }
      }
      started = video_engine_start() || video_engine_running();
    }
    if (!started) {
      snprintf(error_text, sizeof(error_text), "Video engine could not start: %.120s", video_error());
      return 0;
    }
  }
  if (!video_open_urls(&video_track, &audio_track)) {
    snprintf(error_text, sizeof(error_text), "Stream could not start: %.130s", video_error());
    return 0;
  }
  player_paused = 0;
  player_ready = 1;
  page = PAGE_PLAYER;
  return 1;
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
    if (!api_request(path, &r)) {
      free(tok);
      if (!prepare_direct_tracks(id)) {
        snprintf(error_text, sizeof(error_text), "Invidious and direct YouTube playback both failed.");
        return 0;
      }
      return open_prepared_tracks();
    }
  }
  if (!parse_json(r, &j, tok)) {
    http_free(r); free(tok);
    if (!prepare_direct_tracks(id)) {
      snprintf(error_text, sizeof(error_text), "Invalid video information from Invidious and YouTube.");
      return 0;
    }
    return open_prepared_tracks();
  }
  formats = json_get(&j, 0, "adaptiveFormats");
  n = (int)json_count(&j, formats);
  for (i = 0; i < n; ++i) {
    int f = json_at(&j, formats, (uint32_t)i);
    char type[160], resolution[32], index[48], quality[32], bitrate_text[32], url[URL_MAX];
    int h, bitrate;
    token_text(&j, f, "type", type, sizeof(type));
    token_text(&j, f, "resolution", resolution, sizeof(resolution));
    token_text(&j, f, "index", index, sizeof(index));
    h = strchr(resolution, 'x') ? atoi(strchr(resolution, 'x') + 1) : atoi(resolution);
    if (!h) { token_text(&j, f, "qualityLabel", quality, sizeof(quality)); h = atoi(quality); }
    token_text(&j, f, "url", url, sizeof(url));
    if (strstr(type, "video/mp4") && strstr(type, "avc1") && h <= video_height_limit() && h > best_h && range_end(index) >= 0 && url[0]) {
      best_h = h; best_video = f;
    }
    token_text(&j, f, "bitrate", bitrate_text, sizeof(bitrate_text));
    bitrate = atoi(bitrate_text);
    if (strstr(type, "audio/mp4") && strstr(type, "mp4a") && bitrate > best_ab && range_end(index) >= 0 && url[0]) {
      best_ab = bitrate; best_audio = f;
    }
  }
  if (best_video < 0 || best_audio < 0) {
    http_free(r); free(tok);
    if (!prepare_direct_tracks(id)) {
      snprintf(error_text, sizeof(error_text), "No compatible H.264/AAC stream from either playback source.");
      return 0;
    }
    return open_prepared_tracks();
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
  return open_prepared_tracks();
}

static void draw_header(Screen s, const char *name) {
  gfx_rect(s, 0, 0, gfx_width(s), 30, 0x181818);
  gfx_print(s, 10, 6, FONT_BOLD, 0xFFFFFF, "%s", name);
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
  if (video_count > 0 && videos[selected].channel_id[0]) {
    int subscribed = subscription_index(videos[selected].channel_id) >= 0;
    gfx_print(SCREEN_BOTTOM, 12, 174, FONT_SMALL, 0x888888, "START  %s", subscribed ? "Unsubscribe" : "Subscribe");
  }
  gfx_print(SCREEN_BOTTOM, 12, 188, FONT_SMALL, 0x888888, "SELECT  Subscriptions");
  gfx_rect(SCREEN_BOTTOM, 0, 202, 320, 38, 0x181818);
  gfx_print(SCREEN_BOTTOM, 12, 214, FONT_SMALL, 0xFFFFFF, "HOME                 SEARCH");
  gfx_rect(SCREEN_BOTTOM, search_mode ? 162 : 8, 235, 148, 3, 0xD92727);
}
static void draw_keyboard(void) {
  static const char *rows[] = { "1234567890", "QWERTYUIOP", "ASDFGHJKL", "ZXCVBNM" };
  int r, c, x, y;
  gfx_clear(SCREEN_BOTTOM, 0x101010);
  draw_header(SCREEN_BOTTOM, profile_editing ? "Profile name" : "Search YouTube");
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
  gfx_print(SCREEN_BOTTOM, 244, 212, FONT_BOLD, 0xFFFFFF, profile_editing ? "SAVE" : "SEARCH");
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
  static int touch_was_down = 0;
  int x, y, r, c, len, keyw, start;
  if (!hid_touch_down()) {
    touch_was_down = 0;
    return;
  }
  if (touch_was_down) return;
  touch_was_down = 1;
  x = hid_touch_x();
  y = hid_touch_y();
  if (y >= 204) {
    if (x < 100) { size_t n = strlen(search_text); if (n < sizeof(search_text)-2) strcat(search_text, " "); }
    else if (x < 212) { size_t n = strlen(search_text); if (n) search_text[n-1] = 0; }
    else if (search_text[0]) {
      if (profile_editing) {
        snprintf(profile_name, sizeof(profile_name), "%.39s", search_text);
        save_local_account();
        profile_editing = 0;
        page = PAGE_SUBSCRIPTIONS;
        return;
      }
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

  load_local_account();
  net_on_wait(wait_draw);
  gfx_clear(SCREEN_TOP, 0x101010); gfx_clear(SCREEN_BOTTOM, 0x101010);
  draw_header(SCREEN_TOP, "YouTube");
  gfx_print(SCREEN_BOTTOM, 12, 64, FONT_REGULAR, 0xFFFFFF, "Loading YouTube...");
  gfx_present();
  /* Do not occupy the auxiliary ARM11 core while browsing. The video
   * engine is brought up lazily only when the user starts a video. */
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
    if (page == PAGE_SUBSCRIPTIONS) {
      if (keys & KEY_B) page = PAGE_HOME;
      if (keys & KEY_Y) {
        profile_editing = 1;
        snprintf(search_text, sizeof(search_text), "%.39s", profile_name);
        page = PAGE_SEARCH;
        results_loaded = 0;
        continue;
      }
      if ((keys & KEY_UP) && subscription_selected > 0) --subscription_selected;
      if ((keys & KEY_DOWN) && subscription_selected + 1 < subscription_count) ++subscription_selected;
      if ((keys & KEY_LEFT) && subscription_selected >= PAGE_ROWS) subscription_selected -= PAGE_ROWS;
      if ((keys & KEY_RIGHT) && subscription_selected + PAGE_ROWS < subscription_count) subscription_selected += PAGE_ROWS;
      if ((keys & KEY_A) && subscription_count > 0)
        load_channel_feed(subscriptions[subscription_selected].id);
      if ((keys & KEY_X) && subscription_count > 0) {
        for (int i = subscription_selected; i + 1 < subscription_count; ++i)
          subscriptions[i] = subscriptions[i + 1];
        --subscription_count;
        if (subscription_selected >= subscription_count && subscription_selected > 0) --subscription_selected;
        save_local_account();
      }
      draw_subscriptions();
      continue;
    }
    if (page == PAGE_SEARCH) {
      if (profile_editing) {
        if (keys & KEY_B) { profile_editing = 0; page = PAGE_SUBSCRIPTIONS; continue; }
        keyboard_touch();
        gfx_clear(SCREEN_TOP, 0x101010);
        draw_header(SCREEN_TOP, "YouTube");
        gfx_print(SCREEN_TOP, 12, 58, FONT_TITLE, 0xFFFFFF, "Local profile");
        gfx_print(SCREEN_TOP, 12, 100, FONT_REGULAR, 0xBBBBBB, "Enter a name for this device profile.");
        draw_keyboard();
        continue;
      }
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
      if (results_loaded && thumb_next < PAGE_ROWS) {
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
    if (keys & KEY_SELECT) { page = PAGE_SUBSCRIPTIONS; subscription_selected = 0; draw_subscriptions(); continue; }
    if ((keys & KEY_START) && video_count > 0) toggle_subscription();
    if ((keys & KEY_B) && channel_feed_id[0]) { channel_feed_id[0] = 0; load_list(0); }
    if (keys & KEY_Y || (hid_touch_down() && hid_touch_y() >= 202 && hid_touch_x() >= 160)) { search_mode = 1; page = PAGE_SEARCH; search_text[0] = 0; results_loaded = 0; }
    if (keys & KEY_X) load_list(0);
    if (keys & KEY_UP && selected > 0) --selected;
    if (keys & KEY_DOWN && selected + 1 < video_count) ++selected;
    if (keys & KEY_LEFT && selected >= PAGE_ROWS) selected -= PAGE_ROWS;
    if (keys & KEY_RIGHT && selected + PAGE_ROWS < video_count) selected += PAGE_ROWS;
    if ((keys & KEY_A) && video_count > 0) watch_selected();
    draw_results();
    if (results_loaded && thumb_next < PAGE_ROWS) {
      gfx_present();
      load_visible_thumbnails();
    }
  }
  if (player_ready) video_close();
  video_engine_stop();
  clear_thumbnails();
  return 0;
}
