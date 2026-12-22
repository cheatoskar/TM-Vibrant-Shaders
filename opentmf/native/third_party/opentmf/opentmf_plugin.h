/* SPDX-License-Identifier: MIT
 * Copyright (c) 2026 The OpenTMF authors. The plugin SDK headers are MIT (docs/plugin-api/LICENSE); the rest of
 * OpenTMF is GPLv3. */
/*
 * opentmf_plugin.h - OpenTMF native plugin ABI, version 1.
 *
 * STATUS: DRAFT, revision 2 (20.12.2026, after the Horizon/TMVS review). Not implemented. Names, numbers and layouts
 * may change until the first OpenTMF release that loads plugins. Spec, rationale and open points: docs/PLUGIN-API.md.
 *
 * A native plugin is a package folder <data>/plugins/<id>/ with plugin.json and one or more shared libraries:
 *   Windows x64      *.dll      (loaded with LoadLibraryExW + LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | ..._DEFAULT_DIRS)
 *   Linux x86_64     lib*.so    (built with RPATH=$ORIGIN; loaded RTLD_NOW | RTLD_LOCAL)
 *   Android arm64    lib*.so    (every lib*.so of the package copied to app-internal storage, mode 0500, then dlopen)
 * The host owns the window, the renderer, input, the Dear ImGui context and its font atlas, the plugin frame
 * (horizon-ui-core), hotkeys, networking and the game; a plugin gets what it needs through OtmfHostApi.
 *
 * Deliberately close to horizon_plugin.h (Horizon Host ABI 1.13, MIT): event numbers, result codes, game states,
 * panel flags, toast kinds, theme constants, style tokens and most function names are the same, so a Horizon plugin
 * ports with the adapter horizon_on_opentmf.h (written by the Horizon side).
 *
 * Rules for this header
 *   - Platform neutral: no Win32 types, no calling-convention keywords (x86_64 and arm64 each have one C calling
 *     convention; 32-bit is not supported), no wchar_t. Strings are UTF-8, file paths too, '/' in what the host returns.
 *   - Struct sizes (the "size rule", see OTMF_HAS and otmf_fill_callbacks below):
 *       1. Every struct starts with uint32_t size and only grows at the end. Nothing is reordered or removed.
 *       2. A struct one side gives the other to READ (host tables, events, map info, style, plugin's panel defs, toasts,
 *          HTTP requests): the writer sets size = its own sizeof. The reader uses a field only if OTMF_HAS(type, p, field);
 *          missing fields count as 0/NULL.
 *       3. A struct one side fills IN for the other (OtmfPluginCallbacks, OtmfCarState, OtmfGhostInfo, ...): the owner
 *          of the memory sets size = its own sizeof and zero-fills it before the call. The filler writes at most
 *          min(size, its own sizeof) bytes and then sets size to that number. Neither side ever touches a byte past
 *          the smaller of the two sizes.
 *   - OTMF_ABI changes only when something cannot stay compatible; the host refuses a plugin with another OTMF_ABI.
 *     OTMF_ABI_MINOR counts additive changes. A plugin built against a newer minor still loads in an older host.
 *     History: 1.0 first release; 1.1 OtmfHostApi.shader_set_look, shader_get_look (OpenTMF 0.4.0).
 *   - No variadic functions (the host is Rust and cannot define C variadic functions).
 *   - No C++ exception and no Rust panic may cross this boundary: every plugin entry point catches everything
 *     (the adapter's OTMF_GUARD does it). On ELF with a static libc++ the host could not even see the exception.
 *   - Every call into a plugin happens on the host's main thread (window, menus, drawing), unless said otherwise.
 *     The physics runs on its own thread; plugins never run there and never block it.
 *   - The API offers nothing the TMX rules forbid: no racing or brake line, no checkpoint or trigger positions (no
 *     display of them in the world, also offline), no world position or camera pose, no switch for cameras or
 *     MediaTracker, no input injection, no write access to physics, timing or the replay of a run.
 */
#ifndef OPENTMF_PLUGIN_H
#define OPENTMF_PLUGIN_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define OTMF_ABI 1
#define OTMF_ABI_MINOR 1

/* Dear ImGui of the host: exactly 1.91.5, default imconfig.h, the same as Horizon Host. See opentmf_imgui.h. */
#define OTMF_IMGUI_VERSION_NUM 19150

#if defined(OTMF_PLUGIN_BUILD)
#if defined(_WIN32)
#define OTMF_EXPORT __declspec(dllexport)
#else
#define OTMF_EXPORT __attribute__((visibility("default")))
#endif
#else
#define OTMF_EXPORT
#endif

/* 1 when the struct p of type `type` (with its own size field) contains field. Use it before reading any field added
 * after the first release of a struct. (No __typeof__/decltype: MSVC C has neither in a portable form.) */
#define OTMF_HAS(type, p, field) ((p) != NULL && (p)->size >= offsetof(type, field) + sizeof(((type*)0)->field))

/* ------------------------------------------------------------------ game -------------------------- */
#define OTMF_GAME_OPENTMF 0x20u /* continues Horizon's HORIZON_GAME_* mask (0x01..0x10 are the original games) */

#define OTMF_VARIANT_UNKNOWN 0u
#define OTMF_VARIANT_NATIONS 1u
#define OTMF_VARIANT_UNITED  2u

/* ------------------------------------------------------------------ capabilities ------------------ */
/* Declared in OtmfPluginInfo.caps; each also needs its permission in plugin.json. Logging, settings and the data
 * folder need no permission for native plugins. */
#define OTMF_CAP_MENU         0x01u /* draw_menu: a page in the plugin menu                 perm "ui" */
#define OTMF_CAP_OVERLAY      0x02u /* draw_overlay, panels, toasts                          perm "ui" */
/* 0x04u: Horizon's CAP_DEVICE (Direct3D 9). Not offered: ABI 1 does not hand out the GPU device. */
#define OTMF_CAP_GAME_EVENTS  0x08u /* on_event, current_map, car and ghost state            perm "read-game" */
#define OTMF_CAP_GAME_CONTROL 0x10u /* play_map_file, return_to_menu, save_replay            perm "game-control" */
#define OTMF_CAP_NETWORK      0x20u /* http_* to hosts listed in plugin.json                  perm "network" */
#define OTMF_CAP_SHADER       0x40u /* parameters of the shader section of its own package    perm "shader" */
#define OTMF_CAP_FRAME        0x80u /* on_frame: frame timing                                  perm "read-game" */
#define OTMF_CAP_MENU_ENTRY  0x100u /* add_menu_entry (game menu slots; NOT_SUPPORTED until decided) perm "menu" */

/* ------------------------------------------------------------------ plugin flags ------------------ */
#define OTMF_FLAG_SOLO_ONLY   0x01u
#define OTMF_FLAG_ONLINE_OK   0x02u
#define OTMF_FLAG_LIVE_TOGGLE 0x04u

/* ------------------------------------------------------------------ results ----------------------- */
typedef int32_t OtmfResult;
#define OTMF_OK                   0
#define OTMF_ERR_NOT_SUPPORTED   -1
#define OTMF_ERR_WRONG_STATE     -2
#define OTMF_ERR_BLOCKED_ONLINE  -3
#define OTMF_ERR_INVALID_ARG     -4
#define OTMF_ERR_FAILED          -5
#define OTMF_ERR_BUSY            -6
#define OTMF_ERR_WRONG_MAP       -7
#define OTMF_ERR_PERMISSION      -8 /* new: permission missing in plugin.json or not granted by the player */
#define OTMF_ERR_WRONG_THREAD    -9 /* new: main-thread function called from another thread, or the reverse */
#define OTMF_OK_GHOST_AT_RESTART  1

/* play_map_file flags. Allowed states and results: docs/PLUGIN-API.md, 6.12. */
#define OTMF_PLAY_ADD_GHOST 0x01u /* a replay of the running map: ADD its ghost (at most 8) to the running solo race;
                                     never restarts a run. OK = drives now, OK_GHOST_AT_RESTART = from the next start */
#define OTMF_PLAY_AGAINST   0x02u /* a replay: load its map and race against its ghost ("Play against" of the
                                     original's replay dialog); without the flag a replay is watched */

/* ------------------------------------------------------------------ game state (= Horizon) -------- */
typedef enum OtmfGameState {
    OTMF_STATE_UNKNOWN = 0,
    OTMF_STATE_MAIN_MENU = 1,
    OTMF_STATE_SOLO_RACE = 2,  /* any local race: solo, hot seat, split screen (play_mode says which) */
    OTMF_STATE_END_RACE = 3,
    OTMF_STATE_NET_RACE = 4,   /* reserved: OpenTMF has no network play today */
    OTMF_STATE_EDITOR = 5,
    OTMF_STATE_REPLAY = 6,
    OTMF_STATE_LOADING = 7
} OtmfGameState;

typedef enum OtmfPlayMode {
    OTMF_MODE_UNKNOWN = 0,
    OTMF_MODE_SOLO = 1,
    OTMF_MODE_NET = 2,
    OTMF_MODE_EDITOR_TEST = 3,
    OTMF_MODE_REPLAY = 4,
    OTMF_MODE_HOT_SEAT = 5,     /* new */
    OTMF_MODE_SPLIT_SCREEN = 6  /* new: 2-4 local players at once */
} OtmfPlayMode;

/* ------------------------------------------------------------------ events (= Horizon numbers) ---- */
/* Delivered on the main thread at the start of the frame after the physics tick that caused them. Times and speeds
 * in them are the values at that tick. By default only player 0 (hot seat: the player whose turn it is) causes
 * events; subscribe_ex with OTMF_EVENTS_ALL_PLAYERS adds players 1-3 of a split screen. */
typedef enum OtmfEventType {
    OTMF_EVENT_MAP_LOADED = 1,
    OTMF_EVENT_RACE_START = 2,
    OTMF_EVENT_RESPAWN = 3,
    OTMF_EVENT_CHECKPOINT = 4,
    OTMF_EVENT_FINISH = 5,
    OTMF_EVENT_RACE_END = 6,
    OTMF_EVENT_MENU_ENTERED = 7,
    OTMF_EVENT_REPLAY_SAVED = 8,
    OTMF_EVENT_ONLINE_CHANGED = 9,
    OTMF_EVENT_GAME_STATE = 10
} OtmfEventType;

#define OTMF_EVENT_BIT(type) (1ull << (type))
#define OTMF_EVENTS_ALL 0xfffffffffffffffeull /* 63 event types; subscribe_ex takes 64 bits */
#define OTMF_EVENTS_ALL_PLAYERS 0x01u         /* subscribe_ex flag: also split-screen players 1-3 */

/* Times in ms, -1 = unknown. Strings never NULL ("" when unknown). */
typedef struct OtmfMapInfo {
    uint32_t size;
    const char* path;
    const char* uid;
    const char* name;           /* $-codes removed */
    const char* author;
    const char* environment;    /* "Stadium", "Island", "Bay", "Coast", "Desert", "Rally", "Snow" */
    int32_t author_time, gold_time, silver_time, bronze_time;
    uint32_t play_mode;
    int32_t author_score;
    uint32_t is_stunts;
    /* ---- not in Horizon ---- */
    const char* name_formatted;
    const char* mood;           /* "Sunrise", "Day", "Sunset", "Night" */
    const char* map_type;       /* "Race", "Platform", "Puzzle", "Stunts" */
    int32_t laps;
    int32_t checkpoint_count;   /* per lap, without the finish: a number only, never positions */
    const char* comments;       /* the map's comments (TMVS Author's Shader reads "[TMVS] ..." from them) */
} OtmfMapInfo;

typedef struct OtmfEvent {
    uint32_t size;
    uint32_t type;
    uint32_t play_mode;
    int32_t time_ms;
    int32_t checkpoint_index;
    int32_t respawns;
    uint32_t is_local_player;   /* always 1 in ABI 1 */
    uint32_t is_pb;             /* FINISH: better than the profile's record on this map (Horizon: this session) */
    uint32_t end_screen;
    uint32_t is_online;
    uint32_t game_state;
    const OtmfMapInfo* map;
    const char* path;
    const char* source;
    /* ---- not in Horizon ---- */
    int32_t player_index;       /* 0..3 */
    int32_t lap;
    float speed_kmh;            /* CHECKPOINT, FINISH: speed at that tick (what the speedometer showed), else -1 */
} OtmfEvent;

/* ------------------------------------------------------------------ typed race data ---------------- */
/* Replaces Horizon's engine_pointer / reflect_*. One snapshot per frame from the last physics tick. */
#define OTMF_CAR_FOLLOWED -1 /* the car the camera follows (live, replay or video export); 0..3: local players */

#define OTMF_CAR_VALID    0x01u
#define OTMF_CAR_REPLAY   0x02u
#define OTMF_CAR_FINISHED 0x04u
#define OTMF_CAR_RUNNING  0x08u

typedef struct OtmfCarState {   /* filled in by the host (size rule 3) */
    uint32_t size;
    uint32_t flags;
    int32_t player_index;
    int32_t race_time_ms;
    float steer, gas, brake;    /* as the physics got them (live or from the replay) */
    float speed_kmh;
    int32_t gear;
    float rpm;
    int32_t checkpoints_passed;
    int32_t respawns;
    int32_t lap;
    int32_t stunt_score;
} OtmfCarState;

#define OTMF_GHOST_ADDED_BY_ME 0x01u /* this plugin added it (play_map_file + OTMF_PLAY_ADD_GHOST) */
#define OTMF_GHOST_PERSONAL    0x02u /* the player's own best (the game's personal ghost) */

typedef struct OtmfGhostInfo {  /* filled in by the host (size rule 3). Times only: no positions. */
    uint32_t size;
    uint32_t flags;
    int32_t finish_ms;          /* -1 unknown */
    int32_t checkpoint_count;   /* times available through get_ghost_checkpoints */
    char name[64];              /* nickname from the replay, UTF-8, $-codes removed */
    char source[512];           /* replay file path, "" for the game's own */
} OtmfGhostInfo;
/* Deliberately not in ABI 1: world position, rotation, velocity vector, camera pose or matrices, block or trigger
 * geometry, ghost trajectories. Together they would make racing lines and in-world checkpoint display possible. */

/* ------------------------------------------------------------------ game info ---------------------- */
typedef struct OtmfGameInfo {
    uint32_t size;
    uint32_t game;
    const char* game_name;      /* "OpenTMF" */
    const char* host_version;
    const char* platform;       /* "windows-x64", "linux-x64", "android-arm64" */
    const char* language;
    const char* game_folder;    /* the OpenTMF install folder */
    const char* user_folder;    /* the player's TrackMania user folder (Tracks, Replays) */
    const char* install_folder; /* the TMNF/TMUF install whose packs OpenTMF reads */
    uint32_t variant;
    uint32_t safe_mode;
    const char* plugins_folder; /* <data>/plugins/ */
    const char* scripts_folder; /* <data>/scripts/ */
    uint32_t environments;      /* playable environments of the install: bit 0 Stadium, 1 Island, 2 Bay, 3 Coast,
                                   4 Desert (Speed), 5 Rally, 6 Snow (Alpine). TMNF-only install: Stadium only */
} OtmfGameInfo;

/* ------------------------------------------------------------------ UI ----------------------------- */
#define OTMF_PANEL_MENU_PAGE     0x001u
#define OTMF_PANEL_HUD           0x002u
#define OTMF_PANEL_START_HIDDEN  0x004u
#define OTMF_PANEL_NO_BACKGROUND 0x008u
#define OTMF_PANEL_SQUARE        0x010u
#define OTMF_PANEL_OWN_TABS      0x020u
#define OTMF_PANEL_ON_MAP        0x040u
#define OTMF_PANEL_IN_RACE       0x080u
#define OTMF_PANEL_VIDEO         0x100u /* accepted; drawn into exported videos from ABI 1.1 (open point OFFEN-13) */
#define OTMF_PANEL_VIDEO_ON      0x200u
#define OTMF_PANEL_PER_VIEW      0x400u /* new: split screen, one copy per view; draw reads current_view() */

typedef void (*OtmfDrawFn)(void* user);
typedef void (*OtmfCallback)(void* user);

typedef struct OtmfPanelDef {
    uint32_t size;
    const char* key;
    const char* title;
    uint32_t icon;              /* Lucide codepoint from otmf_icons.h (same values as HZ_ICON_*), 0 = none */
    uint32_t flags;
    OtmfDrawFn draw;
    void* user;
    float default_x, default_y, default_w, default_h;
    int32_t default_bg;
} OtmfPanelDef;

#define OTMF_TOAST_INFO  0u
#define OTMF_TOAST_OK    1u
#define OTMF_TOAST_WARN  2u
#define OTMF_TOAST_ERROR 3u
#define OTMF_TOAST_IMPORTANT 0x01u

typedef struct OtmfToast {
    uint32_t size;
    uint32_t kind;
    const char* title;
    const char* text;
    uint32_t icon;
    uint32_t duration_ms;
    uint32_t flags;
} OtmfToast;

#define OTMF_HOST_FLAG_CAPTURE 0x001u
#define OTMF_HOST_FLAG_PHOTO   0x002u
#define OTMF_HOST_FLAG_LAYOUT  0x100u /* read only */

/* Same values as HORIZON_THEME_*, HORIZON_STYLE_*, HORIZON_MENU_*. */
#define OTMF_THEME_STADIUM  0u
#define OTMF_THEME_EXCHANGE 1u
#define OTMF_THEME_CLASSIC  2u
#define OTMF_STYLE_UPPER_LABELS 0x01u
#define OTMF_MENU_FULLSCREEN 0x01u
#define OTMF_MENU_BLUR       0x02u

typedef struct OtmfColor { float r, g, b, a; } OtmfColor;

/* Same tokens and order as HorizonStyle up to card (ABI 1.10). Filled by horizon-ui-core, the same code as in
 * Horizon. Fonts are ImFont* of the host atlas; NULL before the first frame. Read it every frame. */
typedef struct OtmfStyle {
    uint32_t size;
    OtmfColor accent, accent2, accent3, accent_ink;
    OtmfColor ok, warn, bad;
    OtmfColor bg, bg2, surface, text, text2, muted;
    float radius_sm, radius, radius_lg;
    float scale;
    void* font_body;
    void* font_title;
    void* font_mono;
    uint32_t theme;             /* OTMF_THEME_* */
    uint32_t style_flags;       /* OTMF_STYLE_* */
    OtmfColor accent_deep, accent_ground, surface2, surface3, field, field_border, line, row, row_selected;
    OtmfColor button, button_hover, header_band, widget_bg, widget_ghost, widget_you, ahead, behind;
    float radius_pill, radius_widget, skew;
    void* font_label;
    void* font_bold;
    void* font_small;
    uint32_t menu_flags;        /* OTMF_MENU_* */
    OtmfColor menu_tint;
    uint64_t menu_blur;         /* ImTextureID (Horizon: void*; same size on 64-bit, the adapter converts): this frame
                                   blurred, with the game's menus and HUD, over the whole display (uv = position /
                                   DisplaySize). Not only while the plugin menu is open: a window drawn in draw_overlay
                                   may lie on it too, menu_tint over it. Computed only in frames that draw it; 0 while
                                   the player has Blur off. Read it every frame. */
    float menu_blur_w, menu_blur_h; /* its size in pixels (a quarter of the display) */
    void* font_display;
    float widget_alpha;
    OtmfColor card;
    /* ---- not in Horizon ---- */
    void* font_game;            /* the game's list font (United_00.dds of the player's install, own atlas) or NULL.
                                   Draw it with ImGui::PushFont or otmf_game_text (opentmf_imgui.h), never with a bare
                                   ImDrawList::AddText: it lives in another texture */
    float font_game_size;       /* native line height in pixels (38) */
} OtmfStyle;

typedef struct OtmfUiMetrics {
    uint32_t size;
    float scale, content_scale; /* computed by horizon-ui-core's ui::displayScale; content_scale is the player's
                                   ui.content_scale / 100 */
    float display_w, display_h;
    float menu_w, menu_h;
    float page_w, page_h;
    /* ---- not in Horizon ---- */
    float dpi_scale;            /* OS scale factor (informational; not part of scale) */
    int32_t view_count;
    float view_x, view_y, view_w, view_h;
    uint32_t touch;
} OtmfUiMetrics;

#define OTMF_VIDEO_EXPORT 1u
#define OTMF_VIDEO_PHOTO  2u

typedef struct OtmfVideoFrame {
    uint32_t size;
    uint32_t kind;
    uint32_t serial;
    int32_t time_ms;
    float width, height;
    float scale;
} OtmfVideoFrame;

typedef struct OtmfMenuEntry {  /* reserved: add_menu_entry returns NOT_SUPPORTED until OFFEN-2 is decided */
    uint32_t size;
    const char* slot;
    const char* key;
    const char* label;
    OtmfCallback activate;
    void* user;
} OtmfMenuEntry;

/* ------------------------------------------------------------------ network ------------------------ */
/* The only HTTP path on Linux/Android (plugins bring no TLS stack). Any thread may start a request. The host
 * enforces: https only, host names from plugin.json "network.hosts" (also for every redirect), a per-host budget
 * shared by all plugins and OpenTMF's own TMX code, size and time limits, its own User-Agent. */
typedef struct OtmfHttpHeader {
    const char* name;           /* request: as given; response: lower case */
    const char* value;
} OtmfHttpHeader;

#define OTMF_HTTP_FOLLOW_REDIRECTS 0x01u /* follow 3xx (only to allowed hosts); without it 3xx is returned with its
                                            Location header */
#define OTMF_HTTP_CALLBACK_ANY_THREAD 0x02u /* run the callback on the host's network thread instead of the main
                                            thread (for worker code that waits; no main-thread API calls in it) */
#define OTMF_HTTP_LANE_MEDIA 0x04u      /* the host's media lane (images, thumbnails): its own, faster budget */

typedef struct OtmfHttpRequest {
    uint32_t size;
    const char* method;         /* "GET", "POST", "PUT", "HEAD" */
    const char* url;
    const OtmfHttpHeader* headers; /* e.g. Accept; not allowed: Host, Content-Length, Transfer-Encoding,
                                      Connection, Cookie, User-Agent */
    uint32_t header_count;
    const void* body;
    uint32_t body_len;
    uint32_t flags;             /* OTMF_HTTP_* */
    uint32_t timeout_ms;        /* whole request; 0 = 15000, at most 120000 */
    uint32_t max_body;          /* 0 = 16 MiB, at most 64 MiB */
    uint32_t max_redirects;     /* with FOLLOW_REDIRECTS; 0 = 5, at most 10 */
} OtmfHttpRequest;

#define OTMF_HTTP_ERR_NETWORK     -1
#define OTMF_HTTP_ERR_TIMEOUT     -2
#define OTMF_HTTP_ERR_TOO_LARGE   -4
#define OTMF_HTTP_ERR_CANCELLED   -5
#define OTMF_HTTP_ERR_NOT_ALLOWED -6 /* host or redirect target not in the allow list, or network switched off */
#define OTMF_HTTP_ERR_TLS         -7

typedef struct OtmfHttpResponse { /* host owned; valid only during the callback (or until http_free_response) */
    uint32_t size;
    uint64_t request_id;
    int32_t status;             /* HTTP status, or OTMF_HTTP_ERR_* (< 0) */
    const char* final_url;      /* after redirects */
    uint32_t redirects;
    const OtmfHttpHeader* headers; /* all response headers (Location, ETag, Retry-After, Content-Type, ...) */
    uint32_t header_count;
    const void* body;
    uint32_t body_len;
    uint32_t waited_ms;         /* time spent waiting for the host's budget */
} OtmfHttpResponse;

typedef void (*OtmfHttpCallback)(void* user, const OtmfHttpResponse* response);

/* ------------------------------------------------------------------ frame info ------------------ */
#define OTMF_FRAME_BACKGROUND 0x01u /* window without focus or minimised */
#define OTMF_FRAME_LOADING    0x02u
#define OTMF_FRAME_FIRST      0x04u /* first frame after a resize, a map load or a device change */

typedef struct OtmfFrameInfo {
    uint32_t size;
    uint32_t flags;
    uint64_t frame_index;
    double cpu_frame_ms;
    double gpu_frame_ms;        /* -1 without GPU timestamps */
    double present_ms;          /* time spent in present */
    double present_interval_ms;
    double limiter_wait_ms;     /* time the host's frame limiter waited */
    uint32_t width, height;
} OtmfFrameInfo;

/* ------------------------------------------------------------------ picture of the 3D view, GPU times (ABI 1.1) -- */
#define OTMF_VIEW_IMAGE_MAX 2048u /* largest width and height of capture_view */

typedef struct OtmfViewImage {  /* host owned; valid only during the callback */
    uint32_t size;
    OtmfResult result;          /* OTMF_OK; else rgba is NULL (WRONG_STATE: the 3D view went away, FAILED: GPU) */
    uint32_t width, height;     /* as asked for */
    uint32_t row_bytes;         /* bytes from one row to the next, at least 4 * width */
    const void* rgba;           /* RGBA8, sRGB-encoded, alpha 255, rows top to bottom */
} OtmfViewImage;

typedef void (*OtmfViewImageCallback)(void* user, const OtmfViewImage* image);

typedef struct OtmfGpuPassTime {
    const char* name;           /* see gpu_times */
    float ms;                   /* per frame, averaged over the last quarter second or so */
} OtmfGpuPassTime;

typedef struct OtmfGpuTimes {   /* passes and names: host owned, valid until the end of the current call */
    uint32_t size;
    uint32_t count;             /* 0: measuring has just begun, ask again in the next frames */
    const OtmfGpuPassTime* passes;
    float total_ms;             /* sum of passes */
} OtmfGpuTimes;

/* ------------------------------------------------------------------ host API ----------------------- */
typedef struct OtmfPluginHandle_* OtmfPluginHandle;

#define OTMF_LOG_DEBUG 0
#define OTMF_LOG_INFO  1
#define OTMF_LOG_WARN  2
#define OTMF_LOG_ERROR 3

/* One table per plugin, host owned, valid from init until shutdown returns (size rule 2: check OTMF_HAS before using
 * an entry added after 1.0). Pointers the host returns are valid until the end of the current call into the plugin
 * unless said otherwise; everything the plugin passes in is copied. */
#define OTMF_HUD_REPLAY 1u /* the replay viewer's texts and buttons */
#define OTMF_HUD_TOUCH  2u /* the phone's touch buttons */

/* Array element of get_hud_rects: fixed, never grows. Pixels of the window like ImGui's, inside the window. */
typedef struct OtmfHudRect {
    float x, y, w, h;
    uint32_t kind;     /* OTMF_HUD_*; treat unknown kinds as covered too */
    uint32_t reserved; /* 0 */
} OtmfHudRect;

/* Array element of get_mod_packs: fixed, never grows. UTF-8. */
typedef struct OtmfModPack {
    const char* environment; /* folder name of the game: Stadium, Speed, Alpine, Rally, Island, Coast, Bay */
    const char* file;        /* file name with .zip, the value of the setting ResourcePacks.<environment> */
    const char* path;        /* full path of the ZIP */
} OtmfModPack;

#define OTMF_PHOTO_AVAILABLE 1u  /* photo mode can come on now (a race or replay on screen, no split screen) */
#define OTMF_PHOTO_ACTIVE    2u  /* photo mode is on */
#define OTMF_PHOTO_BUSY      4u  /* a photo is being taken: hide windows, photo_set answers BUSY */
#define OTMF_PHOTO_FOCUS_SET 8u  /* focus on a clicked point, else automatic */
#define OTMF_PHOTO_SPLIT     16u /* compare split on (kept while photo mode is off) */
#define OTMF_PHOTO_SWAP      32u /* the other side is on the right */

/* TMVS photo mode for its panel (fill rule 2; out->size set by the plugin), docs/PLUGIN-API.md 8.6a. */
typedef struct OtmfPhotoState {
    uint32_t size;
    uint32_t flags;       /* OTMF_PHOTO_* */
    float zoom;           /* 1..8 */
    float aperture;       /* 0..1 as PhotoDof; f-number = 1.4 * (16 / 1.4)^(1 - aperture) */
    float split_at;       /* the line, 0..1 of the 3D view from its left */
    float view_x, view_y, view_w, view_h; /* the 3D view in the window, 0..1; now always 0, 0, 1, 1 */
    uint32_t tile, tiles; /* large photo: tiles done and in all, else 0 */
    char split_look[64];  /* the other side's look, "" = the game's image; cut like get_string */
} OtmfPhotoState;

/* photo_set: what */
#define OTMF_PHOTO_SET_ZOOM        1u /* value 1..8; photo mode on */
#define OTMF_PHOTO_SET_APERTURE    2u /* value 0..1, until the package's PhotoDof changes */
#define OTMF_PHOTO_SET_CLEAR_FOCUS 3u /* back to the automatic focus; photo mode on */
#define OTMF_PHOTO_SET_SPLIT       4u /* value 0 or 1; 1 also brings photo mode on */
#define OTMF_PHOTO_SET_SPLIT_AT    5u /* value 0..1 */
#define OTMF_PHOTO_SET_SPLIT_SWAP  6u /* value 0 or 1 */
#define OTMF_PHOTO_SET_SPLIT_LOOK  7u /* text: NULL or "" the game's image, a look of the package, or a look file's text */
#define OTMF_PHOTO_LOOK_TEXT_MAX   65536u /* bytes of such a text */

#define OTMF_CLIPS_OFF      0u /* Clips.Enabled 0 */
#define OTMF_CLIPS_STARTING 1u /* the encoder opens; nothing recorded yet */
#define OTMF_CLIPS_RUNNING  2u
#define OTMF_CLIPS_PAUSED   3u /* video export or tiled photo; the buffer stays and can be saved */
#define OTMF_CLIPS_FAILED   4u /* message says why */

/* Instant replay (fill rule 2; out->size set by the plugin), docs/PLUGIN-API.md 8.6b. */
typedef struct OtmfClipsState {
    uint32_t size;
    uint32_t status;         /* OTMF_CLIPS_* */
    uint32_t width, height;  /* of the recorded picture, 0 while none */
    double now_s;            /* the recording's clock at this frame: seconds, monotonic, never set back while the game runs */
    double oldest_s;         /* the oldest picture in the buffer on that clock, -1: empty */
    uint32_t buffer_seconds; /* the length in use (Adaptive buffer: for this map) */
    uint32_t buffer_max;     /* the longest these settings may ask for (memory limit) */
    uint64_t buffer_bytes;   /* held now, pictures and sound */
    uint64_t full_bytes;     /* about what a full buffer takes */
    uint32_t saves;          /* the plugin's saves not finished yet */
    uint32_t sounds;         /* the Clips.SoundSource values that work: bit 0 the game, 1 with microphone, 2 all the PC plays */
    char encoder[64];        /* "NVENC H.264", "" while none; cut like get_string */
    char message[256];       /* FAILED: the reason in one line */
    char folder[512];        /* where clips go, exists; UTF-8, '/' */
} OtmfClipsState;

typedef struct OtmfClipSaved { /* host owned; valid only during the callback */
    uint32_t size;
    OtmfResult result;       /* OTMF_OK, else no file: FAILED (message), WRONG_STATE (nothing of the span was recorded) */
    const char* path;        /* full path, "" without a file */
    const char* message;     /* "" or the reason */
    float seconds;           /* the clip's length */
    uint32_t reserved;       /* 0 */
    uint64_t bytes;
} OtmfClipSaved;

typedef void (*OtmfClipSavedCallback)(void* user, const OtmfClipSaved* clip);

#define OTMF_CLIPS_SAVES_MAX 16u /* open saves per plugin */

typedef struct OtmfHostApi {
    uint32_t size;
    uint32_t abi;
    uint32_t abi_minor;
    OtmfPluginHandle plugin;

    /* log: any thread; text is one line, formatted by the plugin. */
    void (*log)(OtmfPluginHandle plugin, int32_t level, const char* text);

    /* settings: <data>/plugins/settings/<id>.json with Horizon's SettingsFile semantics (spec 6.8). Main thread.
     * get_string returns the full length of the value (like snprintf), writes at most out_size-1 bytes + NUL. */
    int32_t (*get_string)(OtmfPluginHandle plugin, const char* key, const char* fallback, char* out, uint32_t out_size);
    void (*set_string)(OtmfPluginHandle plugin, const char* key, const char* value);
    int32_t (*get_int)(OtmfPluginHandle plugin, const char* key, int32_t fallback);
    void (*set_int)(OtmfPluginHandle plugin, const char* key, int32_t value);
    float (*get_float)(OtmfPluginHandle plugin, const char* key, float fallback);
    void (*set_float)(OtmfPluginHandle plugin, const char* key, float value);
    const char* (*data_folder)(OtmfPluginHandle plugin); /* <data>/plugins/data/<id>/, exists, valid until shutdown */

    /* Dear ImGui (opentmf_imgui.h does the attach) */
    void* (*imgui_context)(void);
    int32_t (*imgui_version)(void);
    void (*imgui_allocators)(void** alloc_fn, void** free_fn, void** user_data);
    /* sizeof of ImGui types in the host build, order: ImGuiIO, ImGuiStyle, ImVec2, ImVec4, ImDrawVert, ImDrawIdx,
     * ImTextureID, ImDrawList, ImDrawCmd, ImFont, ImFontGlyph, ImWchar, ImGuiTableSortSpecs, ... (appended only).
     * Writes min(count, known) values, returns the number the host knows. */
    uint32_t (*imgui_layout)(uint32_t* out, uint32_t count);
    const OtmfStyle* (*style)(void);
    const OtmfUiMetrics* (*ui_metrics)(void);

    /* game state and data (read-game) */
    const OtmfGameInfo* (*game_info)(void);
    int32_t (*get_game_state)(void);
    int32_t (*is_online)(void);
    int32_t (*actions_allowed)(OtmfPluginHandle plugin);
    const OtmfMapInfo* (*current_map)(OtmfPluginHandle plugin);
    OtmfResult (*get_car_state)(OtmfPluginHandle plugin, int32_t car, OtmfCarState* out);
    /* Returns the number of times the run has; writes min(that, capacity). */
    int32_t (*get_checkpoint_times)(OtmfPluginHandle plugin, int32_t car, int32_t* out, int32_t capacity);
    int32_t (*local_player_count)(void);
    int32_t (*ghost_count)(OtmfPluginHandle plugin);
    OtmfResult (*get_ghost)(OtmfPluginHandle plugin, int32_t index, OtmfGhostInfo* out);
    int32_t (*get_ghost_checkpoints)(OtmfPluginHandle plugin, int32_t index, int32_t* out, int32_t capacity);

    /* events */
    void (*subscribe)(OtmfPluginHandle plugin, uint32_t event_mask);  /* Horizon form: events 1..31, player 0 */
    void (*subscribe_ex)(OtmfPluginHandle plugin, uint64_t event_mask, uint32_t flags); /* OTMF_EVENTS_ALL_PLAYERS */
    void (*post_replay_saved)(OtmfPluginHandle plugin, const char* path);

    /* game control (game-control): queued, run at the end of the frame. The result says queued or why not. */
    OtmfResult (*play_map_file)(OtmfPluginHandle plugin, const char* path, uint32_t flags);
    OtmfResult (*return_to_menu)(OtmfPluginHandle plugin);
    OtmfResult (*save_replay)(OtmfPluginHandle plugin, const char* name);

    /* threads: any thread; cb runs on the main thread at the end of a frame. */
    void (*run_on_game_thread)(OtmfPluginHandle plugin, OtmfCallback cb, void* user);

    /* hotkeys */
    int32_t (*register_hotkey)(OtmfPluginHandle plugin, const char* action, const char* name, const char* key_text,
                               OtmfCallback cb, void* user);
    const char* (*hotkey_text)(OtmfPluginHandle plugin, int32_t handle);

    /* UI (ui) */
    int32_t (*menu_open)(void);
    void (*request_restart_note)(OtmfPluginHandle plugin, const char* why);
    /* w*h RGBA8, sRGB-encoded, straight (not premultiplied) alpha, rows top to bottom. Returns an ImTextureID, 0 on
     * failure. Main thread. */
    uint64_t (*create_texture_rgba)(OtmfPluginHandle plugin, uint32_t width, uint32_t height, const void* rgba);
    void (*release_texture)(OtmfPluginHandle plugin, uint64_t texture);
    OtmfResult (*register_panel)(OtmfPluginHandle plugin, const OtmfPanelDef* def);
    void (*unregister_panel)(OtmfPluginHandle plugin, const char* key);
    int32_t (*panel_visible)(OtmfPluginHandle plugin, const char* key);
    void (*set_host_flag)(OtmfPluginHandle plugin, uint32_t flag, int32_t on);
    uint32_t (*host_flags)(void);
    OtmfResult (*open_page)(OtmfPluginHandle plugin, const char* panel_key);
    void (*notify)(OtmfPluginHandle plugin, const OtmfToast* toast); /* any thread */
    OtmfResult (*suspend_widgets)(OtmfPluginHandle plugin, const char* plugin_id, const char* key_prefix, int32_t on);
    OtmfResult (*select_panel)(OtmfPluginHandle plugin, const char* panel_key);
    const OtmfVideoFrame* (*video_frame)(void);
    int32_t (*current_view)(void);
    OtmfResult (*add_menu_entry)(OtmfPluginHandle plugin, const OtmfMenuEntry* entry);
    void (*remove_menu_entry)(OtmfPluginHandle plugin, const char* key);
    const char* (*menu_context_path)(OtmfPluginHandle plugin);

    /* network (network). http_request: any thread; *out_id gets the request id (may be NULL). The callback runs once,
     * also on error and cancel. http_request_sync: worker threads only (WRONG_THREAD on the main thread); blocks until
     * done, *out stays valid until http_free_response. */
    OtmfResult (*http_request)(OtmfPluginHandle plugin, const OtmfHttpRequest* req, OtmfHttpCallback cb, void* user,
                               uint64_t* out_id);
    OtmfResult (*http_request_sync)(OtmfPluginHandle plugin, const OtmfHttpRequest* req, OtmfHttpResponse** out);
    void (*http_free_response)(OtmfPluginHandle plugin, OtmfHttpResponse* response);
    void (*http_cancel)(OtmfPluginHandle plugin, uint64_t request_id);
    void (*http_cancel_all)(OtmfPluginHandle plugin);

    /* shader section of the plugin's own package (shader). Values are clamped to the ranges in plugin.json. */
    OtmfResult (*shader_set_float)(OtmfPluginHandle plugin, const char* param, float value);
    OtmfResult (*shader_set_int)(OtmfPluginHandle plugin, const char* param, int32_t value); /* bool, int, enum, lut */
    OtmfResult (*shader_set_vec4)(OtmfPluginHandle plugin, const char* param, const float xyzw[4]);
    OtmfResult (*shader_get_float)(OtmfPluginHandle plugin, const char* param, float* out);
    OtmfResult (*shader_get_int)(OtmfPluginHandle plugin, const char* param, int32_t* out);
    OtmfResult (*shader_get_vec4)(OtmfPluginHandle plugin, const char* param, float out_xyzw[4]);
    OtmfResult (*shader_set_enabled)(OtmfPluginHandle plugin, const char* pass, int32_t on);
    OtmfResult (*shader_load_look)(OtmfPluginHandle plugin, const char* look_file);

    /* disable_self: any thread. The host stops calling the plugin after the current call returns (only shutdown is
     * still called once at exit), cancels its HTTP requests and lists it as failed with reason until the next start.
     * OTMF_GUARD calls it after catching an exception. */
    void (*disable_self)(OtmfPluginHandle plugin, const char* reason);

    /* ---- ABI 1.1: only after OTMF_HAS(OtmfHostApi, host, shader_set_look) ---- */
    /* Look and intensity level of the shader section (shader), for a settings page (docs/PLUGIN-API.md 8.4).
     * shader_set_look: look_or_empty NULL or "" = auto (looks.per_mood for the map's mood, else looks.default), applied
     * now; else a look name (looks/<name>.ini or <name>-<level>.ini, ".ini" optional). level_or_null NULL keeps the
     * level, else one of looks.levels (case ignored). Applies at once and stores shader.look ("" for auto) and
     * shader.level in the package's settings. INVALID_ARG for an unknown look or level: nothing changed.
     * NOT_SUPPORTED without a (working) shader section. --shader-pack wins at the next load only.
     * shader_get_look: the look in effect (in auto mode the one picked from the mood) and *auto_look = 1 in auto mode;
     * level is "" when the pack has no levels. Every out pointer may be NULL. Strings as in get_string: at most
     * size-1 bytes + NUL, cut when the buffer is too small; the result stays OK (strlen == size-1: maybe cut, ask
     * again with a larger buffer). */
    OtmfResult (*shader_set_look)(OtmfPluginHandle plugin, const char* look_or_empty, const char* level_or_null);
    OtmfResult (*shader_get_look)(OtmfPluginHandle plugin, char* look, size_t look_size, char* level, size_t level_size,
                                  int32_t* auto_look);
    /* Keyboard for a plugin's own ImGui window (ui), docs/PLUGIN-API.md 5.2. While on: hotkeys come first (only F keys
     * while a text field has the focus), then every key and character goes to ImGui; the game does not see a press while
     * ImGui wants the keyboard (io.WantCaptureKeyboard), and never Esc. A release goes where its press went. The host
     * shows ImGui's pointer, also in a race. Several plugins may hold it; each frees only its own. Freed by the host when
     * the plugin is switched off, disabled or stopped after an error. Main thread; repeating a call is harmless.
     * PERMISSION without "ui", NOT_SUPPORTED without an ImGui context. */
    OtmfResult (*capture_keyboard)(OtmfPluginHandle plugin, int32_t on);
    /* Picture of the 3D view without HUD, menus and plugin UI (ui), e.g. for a preset's thumbnail: the largest part in
     * the middle of the view with the aspect ratio width:height, scaled to width x height (1..OTMF_VIEW_IMAGE_MAX
     * each). Taken from the next frame; cb runs once on the main thread at the end of a later frame (usually 1 to 3),
     * nothing waits for the GPU. One open request per plugin (BUSY). WRONG_STATE without a 3D view (menus, loading,
     * editor). A plugin that was switched off meanwhile is not called. Main thread. */
    OtmfResult (*capture_view)(OtmfPluginHandle plugin, uint32_t width, uint32_t height, OtmfViewImageCallback cb,
                               void* user);
    /* GPU time per pass (ui), for a performance page. Asking switches the measurement on; it goes off about a second
     * after the last call, so call it every frame while the page is shown and not otherwise. NOT_SUPPORTED when the GPU
     * has no timestamps. Only passes that ran are listed, in frame order within a group. Names:
     *   scene/<opaque|dynamic|sky|transparent|resolve>  parts of the game's own scene pass (scene/all where the GPU
     *                                                   cannot measure inside a pass), scene/post its post effects
     *   tmvs/<pass>         TMVS effects by their TMVS pass name (tmvs/LinearDepth, tmvs/GI, tmvs/SkyClear ...)
     *   pack/<id>/<pass>    passes of a shader package as named in its plugin.json
     *   host/<step>         what the host draws or copies for shader packages
     * pack/ and host/ are measured only while the TMVS effects run. Fill rule 2; out->size set by the plugin. Main
     * thread. */
    OtmfResult (*gpu_times)(OtmfPluginHandle plugin, OtmfGpuTimes* out);
    /* The areas OpenTMF's own additions to the game's display cover now (ui), docs/PLUGIN-API.md 5.6: place new widgets
     * beside them, leave widgets the player has moved. Returns how many there are; writes min(that, capacity). 0 while
     * none is shown, without "ui" and off the main thread. May change every frame. The original's displays are not
     * reported: ours sit where the game has them. */
    int32_t (*get_hud_rects)(OtmfPluginHandle plugin, OtmfHudRect* out, int32_t capacity);
    /* Replaces the comments of the map open in the track editor (game-control), docs/PLUGIN-API.md 6.12a. Queued, done at
     * the end of the frame; current_map()->comments shows them from the next frame. Nothing is saved: the player saves
     * the map. NULL or text that is not UTF-8: INVALID_ARG. WRONG_STATE unless the editor has a map open, BUSY while
     * loading, PERMISSION, WRONG_THREAD. */
    OtmfResult (*set_map_comments)(OtmfPluginHandle plugin, const char* comments);
    /* 1 when this host knows the host effect `key` of a shader package's param ("host": "tmvs.NeonLight",
     * "improved.ao"), else 0 (also for NULL). An unknown key only sets the uniform. Any thread, no permission. */
    int32_t (*shader_host_key_known)(OtmfPluginHandle plugin, const char* key);
    /* The environment mods the ResourcePacks.* settings can choose (shader), docs/PLUGIN-API.md 8.6: the ZIPs of
     * Skins\<environment>\Mod in the folders the host itself looks in, Stadium first, then by environment and name. A name
     * that is in several folders is listed once, with the file the host would take. Returns how many there are; writes
     * min(that, capacity). The strings are valid until the plugin's next call of this function. Reads the folders on
     * every call: call it when a page opens, not every frame. 0 without "shader" (with OTMF_CAP_SHADER) and off
     * the main thread. */
    int32_t (*get_mod_packs)(OtmfPluginHandle plugin, OtmfModPack* out, int32_t capacity);
    /* TMVS photo mode (shader), docs/PLUGIN-API.md 8.6a: its state for a panel, and what the panel switches. Settings
     * TMVS keeps in its ini (PhotoAuto, PhotoTiles, SplitPhotoLabels ...) stay params with a "tmvs." host key. The keys
     * (F6, F12, wheel) and the messages are the host's. Main thread.
     * photo_set works from the next frame, photo_get_state shows it at once. value is used by the entries that name it,
     * text by SPLIT_LOOK only. A look as text is a file of looks/ (Key=Value) with the name shown in photos under
     * [Info] Name=. INVALID_ARG: unknown `what`, a value that is not finite, an unknown look, a text without a name,
     * over OTMF_PHOTO_LOOK_TEXT_MAX, with a line or value that cannot be read, or without any param of the package;
     * nothing changes then. WRONG_STATE when photo mode is off or cannot come on, BUSY while a photo is taken,
     * NOT_SUPPORTED for SPLIT_LOOK without a shader section, PERMISSION, WRONG_THREAD. */
    OtmfResult (*photo_get_state)(OtmfPluginHandle plugin, OtmfPhotoState* out);
    OtmfResult (*photo_set)(OtmfPluginHandle plugin, uint32_t what, float value, const char* text);
    /* Instant replay (shader), docs/PLUGIN-API.md 8.6b. The settings are the plugin's own Clips.* settings. Main thread.
     * clips_get_state: NOT_SUPPORTED where this build cannot record at all; else OK, also while off.
     * clips_save writes [from_s, to_s] of the clock now_s as an MP4 without encoding again. to_s may lie in the future (at
     * most 60 s): the host waits for it. A start older than the buffer: from the oldest picture on. The cut begins at the
     * key frame at or before from_s. name: UTF-8, no folder and no extension; the host replaces characters a file name
     * cannot have, adds " (2)" ... when it is taken and never overwrites. cb (may be NULL) runs once on the main thread
     * when the file is complete or failed. If the recording ends or restarts first, the save is written up to there.
     * INVALID_ARG: not finite, to_s <= from_s, too far ahead, no name. WRONG_STATE: not RUNNING or PAUSED, or to_s is
     * older than the buffer. BUSY: OTMF_CLIPS_SAVES_MAX open. PERMISSION, WRONG_THREAD, NOT_SUPPORTED. */
    OtmfResult (*clips_get_state)(OtmfPluginHandle plugin, OtmfClipsState* out);
    OtmfResult (*clips_save)(OtmfPluginHandle plugin, double from_s, double to_s, const char* name,
                             OtmfClipSavedCallback cb, void* user);
} OtmfHostApi;

/* ------------------------------------------------------------------ plugin side -------------------- */
typedef struct OtmfPluginInfo {
    uint32_t size;
    uint32_t abi;
    uint32_t abi_minor;
    const char* id;
    const char* name;
    const char* version;
    uint32_t caps;
    uint32_t flags;
    const char* author;
    const char* description;
} OtmfPluginInfo;

/* Host owned, filled by the plugin in otmf_plugin_init (size rule 3): the host zero-fills it and sets size to its
 * sizeof; the plugin builds its own complete table and copies it with otmf_fill_callbacks. Every entry may be NULL. */
typedef struct OtmfPluginCallbacks {
    uint32_t size;
    void (*shutdown)(void);
    void (*set_enabled)(int32_t enabled);
    void (*on_event)(const OtmfEvent* e);
    void (*draw_menu)(void);
    void (*draw_overlay)(void);
    void (*on_frame)(const OtmfFrameInfo* frame);
} OtmfPluginCallbacks;

/* Size rule 3 for the callback table. mine->size must be sizeof(OtmfPluginCallbacks) of the plugin's header.
 *   older plugin, newer host: n = plugin size, the host sees size = n and treats the later entries as NULL;
 *   newer plugin, older host: n = host size, the plugin's later entries are never written.
 * Neither side reads or writes past min(host sizeof, plugin sizeof). */
static inline void otmf_fill_callbacks(OtmfPluginCallbacks* out, const OtmfPluginCallbacks* mine) {
    uint32_t n = out->size < mine->size ? out->size : mine->size;
    uint32_t i;
    if (n < sizeof(uint32_t)) return;
    for (i = (uint32_t)sizeof(uint32_t); i < n; i++) ((unsigned char*)out)[i] = ((const unsigned char*)mine)[i];
    out->size = n;
}

/* The only two exported symbols. */
typedef const OtmfPluginInfo* (*OtmfPluginInfoFn)(void);
typedef int32_t (*OtmfPluginInitFn)(const OtmfHostApi* host, OtmfPluginCallbacks* out); /* 0 = loaded */

#define OTMF_EXPORT_INFO "otmf_plugin_info"
#define OTMF_EXPORT_INIT "otmf_plugin_init"

#ifdef OTMF_PLUGIN_BUILD
OTMF_EXPORT const OtmfPluginInfo* otmf_plugin_info(void);
OTMF_EXPORT int32_t otmf_plugin_init(const OtmfHostApi* host, OtmfPluginCallbacks* out);
#endif

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* OPENTMF_PLUGIN_H */
