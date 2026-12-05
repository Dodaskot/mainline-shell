/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_MOBILE_DOCK_H
#define MAINLINE_MOBILE_DOCK_H

/* The phone's bottom bar (2026-12-04, the owner): «Home on the left as it should be, Apps on the right, Windows and
 * Panel gone; in their place the applications already open, and when you hold one its open windows appear above it,
 * always above their own icon; when the bar holds too many, a soft fade at its ends hides the hard cut and the
 * running applications scroll left and right.»
 *
 * One bar, drawn here and nowhere else, always at the same place: over a shell page, and alone in the strip the
 * shell keeps under an external application (wayland_backend.h). Between Home and Apps stands one icon per
 * application with a window in the compositor, in the order they were opened. A tap returns to the application's
 * most recent window; a hold (or Up on a focused icon) stands its windows above the icon as cards, each focusing
 * its window and carrying a Close key. More icons than fit move under a finger with its momentum and fade out at
 * the ends that hide more. The window overview still rises with a swipe up from the bar and from Apps' Windows
 * tile, the Panel comes down from the top edge and from the status row's key. */
enum {
    D_DOCK_APP = 52100, D_DOCK_WINDOW = 52200, D_DOCK_CLOSE = 52300, D_DOCK_SCRIM = 52400, D_DOCK_PANEL,
    MOBILE_DOCK_APPS = 32, MOBILE_DOCK_SLOT_LP = 56, MOBILE_DOCK_ICON_LP = 40, MOBILE_DOCK_FADE_LP = 28,
    MOBILE_DOCK_HOLD_MS = 420, MOBILE_DOCK_SLOP = 10, MOBILE_DOCK_KEY_MIN_LP = 96,
    MOBILE_DOCK_CARD_W = 232, MOBILE_DOCK_CARD_H = 60, MOBILE_DOCK_CARD_GAP = 8, MOBILE_DOCK_CARDS = 5,
    MOBILE_DOCK_ICON_PX = 72, MOBILE_DOCK_CELL_PX = 256, MOBILE_DOCK_ICONS = 24,
    MOBILE_DOCK_FLING_MS = 325,
};

typedef struct {
    char app[192];
    uint32_t first, front_id;   /* its oldest window places the icon; its most recent one answers a tap */
    uint64_t order;
    int count;
    bool active;
} MobileDockApp;

typedef struct {
    int count;
    MobileDockApp apps[MOBILE_DOCK_APPS];
    bool column;                /* the landscape Panel's vertical bar */
    Rect bar, home, launcher, strip;
    int slot, content, room, origin;
} MobileDock;

static struct {
    float scroll, scroll0, velocity, fling_from, fling_velocity;
    uint64_t fling_at, last_t;
    int at0, across0, last;
    bool armed, dragging;
    char held[192];             /* the application whose windows stand above its icon */
    bool held_focus;            /* opened from the keyboard: the focus goes to its first card */
    uint32_t app_ids[MOBILE_DOCK_APPS], window_ids[MOBILE_DOCK_CARDS];
    Rect cards[MOBILE_DOCK_CARDS];   /* the held application's cards this frame, for the backend's cut-out */
    int card_count;
    Rect strip;
    bool column;
    int room, content, count;
} mobile_dock;

/* The bar alone: an external application is in front and the shell's surface is only the strip under it. */
static bool mobile_dock_alone;

static struct {
    char app[192], name[160];
    uint8_t state;              /* 0 free, 1 wanted, 2 asked, 3 drawn from the theme, 4 has none */
    uint8_t rgba[MOBILE_DOCK_ICON_PX * MOBILE_DOCK_ICON_PX * 4];
} mobile_dock_icons[MOBILE_DOCK_ICONS];
static struct { pid_t pid; char path[PATH_LEN]; uint64_t started; } mobile_dock_job;

static int wayland_window_order_of(int index, bool *active);
static bool wayland_mobile_app_front(void);

/* ---- the open applications ---- */

/* The key windows are grouped by: the application's id; windows without one share a single icon. */
static const char *mobile_dock_app_key(int index) {
    const char *app = wayland_window_app_id(index);
    return app[0] ? app : "?";
}

static int mobile_dock_app_compare(const void *left, const void *right) {
    const MobileDockApp *a = left, *b = right;
    return a->first < b->first ? -1 : a->first > b->first;
}

static void mobile_dock_collect(MobileDock *d) {
    d->count = 0;
    if (!wayland_has_window_management()) return;
    int windows = wayland_window_count();
    bool front = wayland_mobile_app_front();
    for (int index = 0; index < windows; index++) {
        const char *app = mobile_dock_app_key(index);
        uint32_t id = wayland_window_id(index);
        bool active = false;
        uint64_t order = (uint64_t)wayland_window_order_of(index, &active);
        MobileDockApp *entry = NULL;
        for (int n = 0; n < d->count; n++) if (!strcmp(d->apps[n].app, app)) { entry = &d->apps[n]; break; }
        if (!entry) {
            if (d->count == MOBILE_DOCK_APPS) continue;
            entry = &d->apps[d->count++];
            memset(entry, 0, sizeof(*entry));
            copy(entry->app, sizeof(entry->app), app);
            entry->first = id;
        }
        entry->first = MIN(entry->first, id);
        if (!entry->count || order > entry->order || (order == entry->order && id > entry->front_id)) {
            entry->order = order;
            entry->front_id = id;
        }
        entry->count++;
        entry->active = entry->active || (active && front);
    }
    qsort(d->apps, (size_t)d->count, sizeof(d->apps[0]), mobile_dock_app_compare);
}

/* The windows of APP, the most recent first; returns how many of them INDEXES holds. */
static int mobile_dock_windows(const char *app, int indexes[], int limit) {
    int recent[WINDOW_ACTION_CAPACITY], count = wayland_recent_windows(recent, WINDOW_ACTION_CAPACITY), found = 0;
    for (int n = 0; n < count && found < limit; n++)
        if (!strcmp(mobile_dock_app_key(recent[n]), app)) indexes[found++] = recent[n];
    return found;
}

/* ---- their icons ---- */

static int mobile_dock_icon_slot(const char *app, bool claim) {
    int free_slot = -1;
    for (int n = 0; n < MOBILE_DOCK_ICONS; n++) {
        if (mobile_dock_icons[n].state && !strcmp(mobile_dock_icons[n].app, app)) return n;
        if (!mobile_dock_icons[n].state && free_slot < 0) free_slot = n;
    }
    if (!claim || free_slot < 0) return -1;
    memset(&mobile_dock_icons[free_slot], 0, sizeof(mobile_dock_icons[free_slot]));
    copy(mobile_dock_icons[free_slot].app, sizeof(mobile_dock_icons[free_slot].app), app);
    mobile_dock_icons[free_slot].state = 1;
    return free_slot;
}

static void mobile_dock_icons_keep(const MobileDock *d) {
    for (int n = 0; n < MOBILE_DOCK_ICONS; n++) {
        if (!mobile_dock_icons[n].state || mobile_dock_icons[n].state == 2) continue;
        bool open = false;
        for (int k = 0; k < d->count; k++) open = open || !strcmp(d->apps[k].app, mobile_dock_icons[n].app);
        if (!open) mobile_dock_icons[n].state = 0;
    }
}

/* The theme's icons for the open applications come from the desktop helper, apart from its one job at a time. */
static void mobile_dock_icons_ask(App *a) {
    if (mobile_dock_job.pid || !desktop_helper_path[0]) return;
    char *args[8 + MOBILE_DOCK_ICONS] = {a->python, "-B", desktop_helper_path, "--output", mobile_dock_job.path, "window-icons"};
    int count = 6;
    for (int n = 0; n < MOBILE_DOCK_ICONS; n++)
        if (mobile_dock_icons[n].state == 1 && mobile_dock_icons[n].app[0]) args[count++] = mobile_dock_icons[n].app;
    if (count == 6) return;
    args[count] = NULL;
    if (snprintf(mobile_dock_job.path, sizeof(mobile_dock_job.path), "%s/dock-icons-%ld.json", a->workdir, (long)getpid()) >=
        (int)sizeof(mobile_dock_job.path)) return;
    unlink(mobile_dock_job.path);
    pid_t pid = fork();
    if (pid < 0) return;
    if (pid == 0) {
        (void)close_range(3, ~0u, 0);
        unsetenv("A22X_RECOVERY_LOCK_FD"); unsetenv("A22X_RECOVERY_LOCK_SHARED"); unsetenv("A22X_LOCK_WAIT_UNTIL");
        int null = open("/dev/null", O_RDWR);
        if (null >= 0) { dup2(null, 0); dup2(null, 1); if (null > 2) close(null); }
        execv(a->python, args);
        _exit(127);
    }
    mobile_dock_job.pid = pid;
    mobile_dock_job.started = milliseconds();
    for (int n = 0; n < MOBILE_DOCK_ICONS; n++) if (mobile_dock_icons[n].state == 1) mobile_dock_icons[n].state = 2;
}

static void mobile_dock_icons_accept(const Json *j) {
    int list = json_get(j, 0, "icons");
    if (list < 0 || j->tokens[list].type != J_ARRAY) return;
    for (int i = list + 1; i < j->count && j->tokens[i].start < j->tokens[list].end; i = json_next(j, i)) {
        char app[192];
        jstring(j, i, "app", app, sizeof(app));
        int slot = mobile_dock_icon_slot(app, false);
        if (slot < 0) continue;
        jstring(j, i, "name", mobile_dock_icons[slot].name, sizeof(mobile_dock_icons[slot].name));
        int raster = json_get(j, i, "icon_rgba");
        if (raster < 0 || j->tokens[raster].type != J_STRING) continue;
        JsonToken t = j->tokens[raster];
        int length = t.end - t.start;
        if (length != (int)((sizeof(mobile_dock_icons[slot].rgba) + 2) / 3 * 4)) continue;
        int state = 0;
        guint save = 0;
        if (g_base64_decode_step(j->text + t.start, (gsize)length, mobile_dock_icons[slot].rgba, &state, &save) ==
            sizeof(mobile_dock_icons[slot].rgba)) mobile_dock_icons[slot].state = 3;
    }
}

static void mobile_dock_icons_tick(App *a) {
    if (mobile_dock_job.pid) {
        int status = 0;
        pid_t done = waitpid(mobile_dock_job.pid, &status, WNOHANG);
        if (done == mobile_dock_job.pid || (done < 0 && errno == ECHILD)) {
            mobile_dock_job.pid = 0;
            char *data = desktop_read_json(mobile_dock_job.path);
            JsonToken *tokens = calloc(4096, sizeof(*tokens));
            Json j;
            if (data && tokens && json_parse(&j, data, tokens, 4096) > 0 && json_bool(&j, json_get(&j, 0, "ok"), 0))
                mobile_dock_icons_accept(&j);
            free(tokens); free(data);
            unlink(mobile_dock_job.path);
            for (int n = 0; n < MOBILE_DOCK_ICONS; n++) if (mobile_dock_icons[n].state == 2) mobile_dock_icons[n].state = 4;
            a->dirty = true;
        } else if (a->now > mobile_dock_job.started + 20000u) {
            kill(mobile_dock_job.pid, SIGTERM);
            mobile_dock_job.started = a->now;
        }
    }
    bool wanted = false;
    for (int n = 0; n < MOBILE_DOCK_ICONS; n++) wanted = wanted || mobile_dock_icons[n].state == 1;
    if (wanted) mobile_dock_icons_ask(a);
}

/* The name a screen reader says for an application: its desktop entry's, else its most recent window's title. */
static const char *mobile_dock_app_name(const MobileDockApp *app) {
    int slot = mobile_dock_icon_slot(app->app, false);
    if (slot >= 0 && mobile_dock_icons[slot].name[0]) return mobile_dock_icons[slot].name;
    if (!strcmp(app->app, mobile_terminal_app_id)) return tr("Terminal");
    for (int n = 0; n < wayland_window_count(); n++)
        if (wayland_window_id(n) == app->front_id) return wayland_window_title(n);
    return strcmp(app->app, "?") ? app->app : tr("Application");
}

/* ---- one icon's cell, composed apart so its alpha can fade toward the ends of the strip ---- */

static void mobile_dock_cell_round(uint8_t *cell, int width, int height, float x0, float y0, float x1, float y1,
                                   float radius, uint32_t color, unsigned alpha) {
    radius = fminf(radius, fminf((x1 - x0) * .5f, (y1 - y0) * .5f));
    for (int y = MAX(0, (int)floorf(y0)); y < MIN(height, (int)ceilf(y1)); y++) {
        for (int x = MAX(0, (int)floorf(x0)); x < MIN(width, (int)ceilf(x1)); x++) {
            float cx = (float)x + .5f, cy = (float)y + .5f;
            float dx = fmaxf(fmaxf(x0 + radius - cx, cx - (x1 - radius)), 0.f);
            float dy = fmaxf(fmaxf(y0 + radius - cy, cy - (y1 - radius)), 0.f);
            float cover = CLAMP(radius - sqrtf(dx * dx + dy * dy) + .5f, 0.f, 1.f);
            cover = fminf(cover, CLAMP(fminf(fminf(cx - x0, x1 - cx), fminf(cy - y0, y1 - cy)) + .5f, 0.f, 1.f));
            unsigned source = (unsigned)lroundf(cover * (float)alpha);
            if (!source) continue;
            uint8_t *p = cell + 4 * (y * width + x);
            unsigned keep = 255u - source;
            p[0] = (uint8_t)((((color >> 16) & 255u) * source + p[0] * keep + 127u) / 255u);
            p[1] = (uint8_t)((((color >> 8) & 255u) * source + p[1] * keep + 127u) / 255u);
            p[2] = (uint8_t)(((color & 255u) * source + p[2] * keep + 127u) / 255u);
            p[3] = (uint8_t)(source + (p[3] * keep + 127u) / 255u);
        }
    }
}

/* The theme's 72-pixel icon laid into the cell at SIZE pixels, filtered. */
static void mobile_dock_cell_icon(uint8_t *cell, int width, int height, int left, int top, int size, const uint8_t *icon) {
    for (int y = 0; y < size; y++) {
        int cy = top + y;
        if (cy < 0 || cy >= height) continue;
        float sy = ((float)y + .5f) * MOBILE_DOCK_ICON_PX / (float)size - .5f;
        int y0 = CLAMP((int)floorf(sy), 0, MOBILE_DOCK_ICON_PX - 1), y1 = MIN(y0 + 1, MOBILE_DOCK_ICON_PX - 1);
        float fy = CLAMP(sy - (float)y0, 0.f, 1.f);
        for (int x = 0; x < size; x++) {
            int cx = left + x;
            if (cx < 0 || cx >= width) continue;
            float sx = ((float)x + .5f) * MOBILE_DOCK_ICON_PX / (float)size - .5f;
            int x0 = CLAMP((int)floorf(sx), 0, MOBILE_DOCK_ICON_PX - 1), x1 = MIN(x0 + 1, MOBILE_DOCK_ICON_PX - 1);
            float fx = CLAMP(sx - (float)x0, 0.f, 1.f), sum[4] = {0};
            const uint8_t *taps[4] = {icon + 4 * (y0 * MOBILE_DOCK_ICON_PX + x0), icon + 4 * (y0 * MOBILE_DOCK_ICON_PX + x1),
                                      icon + 4 * (y1 * MOBILE_DOCK_ICON_PX + x0), icon + 4 * (y1 * MOBILE_DOCK_ICON_PX + x1)};
            float weights[4] = {(1.f - fx) * (1.f - fy), fx * (1.f - fy), (1.f - fx) * fy, fx * fy};
            for (int k = 0; k < 4; k++) {
                float alpha = (float)taps[k][3] / 255.f * weights[k];
                sum[0] += (float)taps[k][0] * alpha; sum[1] += (float)taps[k][1] * alpha;
                sum[2] += (float)taps[k][2] * alpha; sum[3] += alpha * 255.f;
            }
            unsigned source = (unsigned)lroundf(sum[3]);
            if (!source) continue;
            uint8_t *p = cell + 4 * (cy * width + cx);
            unsigned keep = 255u - MIN(255u, source);
            p[0] = (uint8_t)MIN(255.f, sum[0] + (float)(p[0] * keep) / 255.f);
            p[1] = (uint8_t)MIN(255.f, sum[1] + (float)(p[1] * keep) / 255.f);
            p[2] = (uint8_t)MIN(255.f, sum[2] + (float)(p[2] * keep) / 255.f);
            p[3] = (uint8_t)MIN(255u, source + p[3] * keep / 255u);
        }
    }
}

/* An application without a themed icon: a tile of its own tone with a window drawn on it. */
static void mobile_dock_cell_plain(uint8_t *cell, int width, int height, int left, int top, int size, const char *app) {
    static const int tones[] = {0, 2, 3, 4, 1, 5};
    int tone = tones[g_str_hash(app) % G_N_ELEMENTS(tones)];
    uint32_t fill = ui_theme->tile_fill[tone], ink = ui_theme->tile_ink[tone];
    float s = (float)size, x = (float)left, y = (float)top;
    mobile_dock_cell_round(cell, width, height, x, y, x + s, y + s, s * .26f, fill, 255u);
    mobile_dock_cell_round(cell, width, height, x + s * .22f, y + s * .26f, x + s * .78f, y + s * .74f, s * .08f, ink, 230u);
    mobile_dock_cell_round(cell, width, height, x + s * .27f, y + s * .40f, x + s * .73f, y + s * .69f, s * .04f, fill, 255u);
}

/* The share of a column at lp position AT that shows: full inside the strip, fading over the last lp to an end
   that hides more icons. */
static float mobile_dock_fade(float at, int start, int end, bool before, bool after) {
    float shown = 1.f;
    if (before) shown = fminf(shown, (at - (float)start) / (float)MOBILE_DOCK_FADE_LP);
    if (after) shown = fminf(shown, ((float)end - at) / (float)MOBILE_DOCK_FADE_LP);
    shown = CLAMP(shown, 0.f, 1.f);
    return shown * shown * (3.f - 2.f * shown);
}

static void mobile_dock_cell(App *a, const MobileDock *d, Rect cell, const MobileDockApp *app, int id) {
    static uint8_t pixels[MOBILE_DOCK_CELL_PX * MOBILE_DOCK_CELL_PX * 4];
    int width = MIN(nx(cell.x + cell.w) - nx(cell.x), MOBILE_DOCK_CELL_PX), height = MIN(nx(cell.y + cell.h) - nx(cell.y), MOBILE_DOCK_CELL_PX);
    if (width <= 0 || height <= 0) return;
    memset(pixels, 0, (size_t)width * (size_t)height * 4u);
    bool down = pressed(a, id), over = a->mouse_shown && inside(cell, a->mouse_x, a->mouse_y) && inside(d->strip, a->mouse_x, a->mouse_y);
    bool light = fx_light();
    float unit = canvas_unit;
    if (down || over || app->active) {
        unsigned alpha = down ? (light ? 150u : 64u) : app->active ? (light ? 110u : 44u) : (light ? 70u : 30u);
        mobile_dock_cell_round(pixels, width, height, 3.f * unit, 2.f * unit, (float)width - 3.f * unit, (float)height - 2.f * unit,
                               14.f * unit, app->active && !down ? mix_rgb(ui_theme->tile_fill[3], 0xffffffu, 120u) : 0xffffffu, alpha);
    }
    int size = nx(MOBILE_DOCK_ICON_LP), left = (width - size) / 2, top = (height - size) / 2 - nx(3);
    int slot = mobile_dock_icon_slot(app->app, true);
    if (slot >= 0 && mobile_dock_icons[slot].state == 3)
        mobile_dock_cell_icon(pixels, width, height, left, top, size, mobile_dock_icons[slot].rgba);
    else mobile_dock_cell_plain(pixels, width, height, left, top, size, app->app);
    /* the mark under an application: a short bar under the one in front, a dot under the others */
    float mark = (app->active ? 16.f : 5.f) * unit, thick = 4.f * unit, bottom = (float)height - 3.f * unit;
    mobile_dock_cell_round(pixels, width, height, ((float)width - mark) * .5f, bottom - thick, ((float)width + mark) * .5f, bottom,
                           thick * .5f, app->active ? ORANGE : TEXT, app->active ? 255u : 150u);
    /* fade toward an end that hides more, then hand the cell to the canvas with straight alpha */
    bool before = d->content > d->room && mobile_dock.scroll > .5f;
    bool after = d->content > d->room && mobile_dock.scroll < (float)(d->content - d->room) - .5f;
    int start = d->column ? d->strip.y : d->strip.x, end = start + (d->column ? d->strip.h : d->strip.w);
    for (int y = 0; y < height; y++) {
        for (int x = 0; x < width; x++) {
            uint8_t *p = pixels + 4 * (y * width + x);
            if (!p[3]) continue;
            float at = d->column ? (float)cell.y + ((float)y + .5f) / unit : (float)cell.x + ((float)x + .5f) / unit;
            float shown = mobile_dock_fade(at, start, end, before, after);
            unsigned alpha = (unsigned)lroundf((float)p[3] * shown);
            if (!alpha) { p[3] = 0; continue; }
            p[0] = (uint8_t)MIN(255u, p[0] * 255u / p[3]);
            p[1] = (uint8_t)MIN(255u, p[1] * 255u / p[3]);
            p[2] = (uint8_t)MIN(255u, p[2] * 255u / p[3]);
            p[3] = (uint8_t)alpha;
        }
    }
    canvas_rgba(a->pixels, canvas_bounds(a), nx(cell.x), nx(cell.y), pixels, width, height);
}

/* ---- where everything stands ---- */

static int mobile_dock_key_width(int limit) {
    int widest = 0;
    for (int tab = TAB_OVERVIEW; tab <= TAB_SYSTEMS; tab++)
        widest = MAX(widest, canvas_units(desktop_single_line(desktop_tab_label(tab), MOBILE_FONT_LABEL_BOLD, -1)->measured));
    /* room for the word; a short one still gets a key of a quarter of a narrow bar, 96 lp of a wide one */
    return MAX(widest + 24, MIN(MOBILE_DOCK_KEY_MIN_LP, limit));
}

static float mobile_dock_scroll_max(const MobileDock *d) {
    return (float)MAX(0, d->content - d->room);
}

/* The position of the row of icons now: under a finger, coasting on its momentum, or at rest. */
static float mobile_dock_scroll_now(const App *a, const MobileDock *d) {
    float most = mobile_dock_scroll_max(d), at = mobile_dock.scroll;
    if (!mobile_dock.dragging && mobile_dock.fling_at) {
        float t = (float)(a->now - mobile_dock.fling_at);
        at = mobile_dock.fling_from + mobile_dock.fling_velocity * (float)MOBILE_DOCK_FLING_MS * (1.f - expf(-t / (float)MOBILE_DOCK_FLING_MS));
        if (t > 6.f * MOBILE_DOCK_FLING_MS || at <= 0.f || at >= most) mobile_dock.fling_at = 0;
    }
    if (mobile_dock.dragging) return CLAMP(at, -40.f, most + 40.f);
    return CLAMP(at, 0.f, most);
}

static void mobile_dock_layout(App *a, MobileDock *d, Rect bar, bool column) {
    mobile_dock_collect(d);
    d->bar = bar; d->column = column;
    if (column) {
        d->home = (Rect){bar.x + 5, bar.y + 5, bar.w - 10, MOBILE_CONTROL_LP};
        d->launcher = (Rect){bar.x + 5, bar.y + bar.h - 5 - MOBILE_CONTROL_LP, bar.w - 10, MOBILE_CONTROL_LP};
        d->strip = (Rect){bar.x, d->home.y + d->home.h + 4, bar.w, MAX(0, d->launcher.y - 4 - d->home.y - d->home.h - 4)};
        d->slot = 52; d->room = d->strip.h;
    } else {
        int side = mobile_dock_key_width(bar.w / 4);
        d->home = (Rect){bar.x + 3, bar.y + 3, side - 6, bar.h - 6};
        d->launcher = (Rect){bar.x + bar.w - side + 3, bar.y + 3, side - 6, bar.h - 6};
        d->strip = (Rect){bar.x + side, bar.y, MAX(0, bar.w - 2 * side), bar.h};
        d->slot = MOBILE_DOCK_SLOT_LP; d->room = d->strip.w;
    }
    d->content = d->count * d->slot;
    if (mobile_dock.column != column) { mobile_dock.scroll = 0.f; mobile_dock.fling_at = 0; mobile_dock.dragging = false; }
    mobile_dock.strip = d->strip; mobile_dock.column = column;
    mobile_dock.room = d->room; mobile_dock.content = d->content; mobile_dock.count = d->count;
    mobile_dock.scroll = mobile_dock_scroll_now(a, d);
    if (!mobile_dock.dragging && !mobile_dock.fling_at) mobile_dock.scroll = CLAMP(mobile_dock.scroll, 0.f, mobile_dock_scroll_max(d));
    int start = column ? d->strip.y : d->strip.x;
    d->origin = d->content <= d->room ? start + (d->room - d->content) / 2 : start - (int)lroundf(mobile_dock.scroll);
}

static Rect mobile_dock_slot(const MobileDock *d, int n) {
    if (d->column) return (Rect){d->strip.x + (d->strip.w - MOBILE_DOCK_SLOT_LP) / 2, d->origin + n * d->slot, MOBILE_DOCK_SLOT_LP, d->slot};
    return (Rect){d->origin + n * d->slot, d->bar.y + 4, d->slot, d->bar.h - 8};
}

static int mobile_dock_held_app(const MobileDock *d) {
    if (!mobile_dock.held[0]) return -1;
    for (int n = 0; n < d->count; n++) if (!strcmp(d->apps[n].app, mobile_dock.held)) return n;
    return -1;
}

static bool mobile_dock_popup_open(void) { return mobile_dock.held[0] != 0; }

static void mobile_dock_dismiss_popup(App *a) {
    if (!mobile_dock.held[0]) return;
    mobile_dock.held[0] = 0; mobile_dock.held_focus = false; mobile_dock.card_count = 0;
    a->focus = -1; a->dirty = true;
}

/* The slot a keyboard focus stood on in the last frame, to keep it in sight. */
static int mobile_dock_focus_slot(const App *a) {
    if (a->focus < 0 || a->focus >= a->button_count) return -1;
    int id = a->buttons[a->focus].action;
    return id >= D_DOCK_APP && id < D_DOCK_APP + MOBILE_DOCK_APPS ? id - D_DOCK_APP : -1;
}

/* ---- drawing ---- */

static void mobile_dock_key(App *a, Rect key, int tab, int glyph, bool selected, bool column) {
    int radius = column ? 16 : 20, id = A_TAB + tab;
    /* The destination shown is a raised glass pill, lightly lavender; the other glows under the finger. */
    if (selected) {
        if (ui_effects == FX_OFF) veil(a, key, radius, ui_theme->tile_fill[3], 255u);
        else { desktop_settings_tile(a, key, 0, radius, -1); veil(a, key, radius, ui_theme->tile_fill[3], 60u); }
    } else if (pressed(a, id) || (a->mouse_shown && inside(key, a->mouse_x, a->mouse_y)))
        mobile_touch_glow(a, key, radius, 3, pressed(a, id));
    const char *label = desktop_tab_label(tab);
    if (column) {
        icon(a, glyph, key.x + 10, key.y + 12, MOBILE_ICON_LP, ORANGE);
        mobile_home_label(a, (Rect){key.x + 42, key.y, key.w - 48, key.h}, MOBILE_FONT_LABEL_BOLD, 1, TEXT, label, false);
    } else {
        icon(a, glyph, key.x + (key.w - 26) / 2, key.y + 4, 26, ORANGE);
        mobile_home_label(a, (Rect){key.x + 3, key.y + 31, key.w - 6, 24}, MOBILE_FONT_LABEL_BOLD, 1, TEXT, label, true);
    }
    register_labeled_button(a, key, id, true, 0, label);
}

/* The held application's windows, as cards standing above its icon (beside it in the column). */
static void mobile_dock_popup(App *a, const MobileDock *d, int held) {
    const MobileDockApp *app = &d->apps[held];
    int indexes[MOBILE_DOCK_CARDS], count = mobile_dock_windows(app->app, indexes, MOBILE_DOCK_CARDS);
    if (!count) { mobile_dock_dismiss_popup(a); return; }
    mobile_dock.card_count = count;
    Rect slot = mobile_dock_slot(d, held);
    int width_all = mobile_home_width(), cx = slot.x + slot.w / 2, cy = slot.y + slot.h / 2;
    int width = d->column ? MIN(MOBILE_DOCK_CARD_W, width_all - d->bar.x - d->bar.w - 2 * MOBILE_GRID_GAP_LP)
                          : MIN(MOBILE_DOCK_CARD_W, 2 * MIN(cx - 8, width_all - 8 - cx));
    int step = MOBILE_DOCK_CARD_H + MOBILE_DOCK_CARD_GAP, tall = count * step - MOBILE_DOCK_CARD_GAP;
    int left = d->column ? d->bar.x + d->bar.w + MOBILE_GRID_GAP_LP : cx - width / 2;
    int bottom = d->column ? CLAMP(cy + tall / 2, MOBILE_HOME_STATUS_HEIGHT + tall, mobile_home_height() - 8) : d->bar.y - 10;
    int slot_icon = mobile_dock_icon_slot(app->app, false);
    for (int k = 0; k < count; k++) {
        /* the most recent window stands nearest to the icon */
        Rect card = {left, bottom - (k + 1) * step + MOBILE_DOCK_CARD_GAP, width, MOBILE_DOCK_CARD_H};
        Rect close = {card.x + card.w - MOBILE_CONTROL_LP - 6, card.y + (card.h - MOBILE_CONTROL_LP) / 2, MOBILE_CONTROL_LP, MOBILE_CONTROL_LP};
        Rect open = {card.x, card.y, card.w - MOBILE_CONTROL_LP - 10, card.h};
        const char *title = wayland_window_title(indexes[k]);
        char focus_name[320], close_name[320];
        snprintf(focus_name, sizeof(focus_name), "%s: %s", tr("Focus"), title);
        snprintf(close_name, sizeof(close_name), "%s: %s", tr("Close"), title);
        mobile_dock.window_ids[k] = wayland_window_id(indexes[k]);
        mobile_dock.cards[k] = card;
        desktop_settings_tile(a, card, D_DOCK_WINDOW + k, 20, -1);
        static uint8_t small[64 * 64 * 4];
        int size = MIN(nx(28), 64);
        memset(small, 0, (size_t)size * (size_t)size * 4u);
        if (slot_icon >= 0 && mobile_dock_icons[slot_icon].state == 3) mobile_dock_cell_icon(small, size, size, 0, 0, size, mobile_dock_icons[slot_icon].rgba);
        else mobile_dock_cell_plain(small, size, size, 0, 0, size, app->app);
        for (int p = 0; p < size * size; p++) {
            uint8_t *q = small + 4 * p;
            if (q[3]) { q[0] = (uint8_t)MIN(255u, q[0] * 255u / q[3]); q[1] = (uint8_t)MIN(255u, q[1] * 255u / q[3]); q[2] = (uint8_t)MIN(255u, q[2] * 255u / q[3]); }
        }
        canvas_rgba(a->pixels, canvas_bounds(a), nx(card.x + 14), nx(card.y + (card.h - 28) / 2), small, size, size);
        raw_text(true);
        mobile_home_label(a, (Rect){card.x + 52, card.y + 4, open.w - 56, card.h - 8}, MOBILE_FONT_BODY, 2, TEXT, title, false);
        raw_text(false);
        register_labeled_button(a, open, D_DOCK_WINDOW + k, true, 0, focus_name);
        if (pressed(a, D_DOCK_CLOSE + k)) mobile_touch_face(a, close, MOBILE_CONTROL_LP / 2, true);
        icon(a, ICON_CLOSE, close.x + (close.w - 22) / 2, close.y + (close.h - 22) / 2, 22, ORANGE);
        register_labeled_button(a, close, D_DOCK_CLOSE + k, true, 0, close_name);
    }
    if (mobile_dock.held_focus) {
        for (int n = 0; n < a->button_count; n++) if (a->buttons[n].action == D_DOCK_WINDOW) { a->focus = n; break; }
        mobile_dock.held_focus = false;
        desktop_focus_visible = true;
    }
}

static void mobile_dock_draw(App *a, Rect bar, bool column) {
    MobileDock d;
    int focus_slot = mobile_dock_focus_slot(a);   /* read before this frame registers its buttons */
    mobile_dock_layout(a, &d, bar, column);
    mobile_dock_icons_keep(&d);
    int held = mobile_dock_held_app(&d);
    if (held < 0 && mobile_dock.held[0]) mobile_dock_dismiss_popup(a);
    if (held >= 0) {
        /* the cards are the only thing to touch: the page under them is washed out and offers nothing */
        a->button_count = 0;
        if (!mobile_dock_alone) veil(a, (Rect){0, 0, mobile_home_width(), mobile_home_height()}, 0, BG, fx_light() ? 120u : 140u);
    }
    desktop_settings_tile(a, bar, 0, column ? 22 : 24, -1);
    /* a keyboard focus brings its icon into sight */
    if (focus_slot >= 0 && focus_slot < d.count && d.content > d.room && !mobile_dock.dragging) {
        float from = (float)(focus_slot * d.slot), to = from + (float)d.slot - (float)d.room;
        if (mobile_dock.scroll > from || mobile_dock.scroll < to) {
            mobile_dock.scroll = CLAMP(mobile_dock.scroll > from ? from : to, 0.f, mobile_dock_scroll_max(&d));
            mobile_dock.fling_at = 0;
            mobile_dock_layout(a, &d, bar, column);
        }
    }
    int selected = held >= 0 || mobile_dock_alone ? -1 : desktop_selected_tab(a);
    if (held >= 0) mobile_dock_popup(a, &d, held);
    mobile_dock_key(a, d.home, TAB_OVERVIEW, ICON_HOME, selected == TAB_OVERVIEW, column);
    Rect clip = a->clip;
    bool clipped = a->clip_active;
    a->clip = d.strip; a->clip_active = true;
    int start = column ? d.strip.y : d.strip.x, end = start + d.room;
    for (int n = 0; n < d.count; n++) {
        Rect cell = mobile_dock_slot(&d, n);
        int from = column ? cell.y : cell.x, to = from + d.slot;
        mobile_dock.app_ids[n] = d.apps[n].front_id;
        Rect hit = cell;
        if (to <= start || from >= end) {
            /* out of sight: still a place for the keyboard focus, which brings it in */
            if (column) hit = (Rect){cell.x, to <= start ? start : end - 1, cell.w, 1};
            else hit = (Rect){to <= start ? start : end - 1, cell.y, 1, cell.h};
        } else {
            mobile_dock_cell(a, &d, cell, &d.apps[n], D_DOCK_APP + n);
            if (column) { hit.y = MAX(from, start); hit.h = MIN(to, end) - hit.y; }
            else { hit.x = MAX(from, start); hit.w = MIN(to, end) - hit.x; }
        }
        raw_text(true);
        register_labeled_button(a, hit, D_DOCK_APP + n, true, 0, mobile_dock_app_name(&d.apps[n]));
        raw_text(false);
    }
    a->clip = clip; a->clip_active = clipped;
    mobile_dock_key(a, d.launcher, TAB_SYSTEMS, ICON_LAYERS, selected == TAB_SYSTEMS, column);
    if (held >= 0)
        register_labeled_button(a, (Rect){0, 0, mobile_home_width(), mobile_home_height()}, D_DOCK_SCRIM, true, 0, tr("Close"));
}

/* ---- touch, wheel, keys, time ---- */

/* A finger across the row of icons moves it when it holds more than fits; let go, the row coasts. */
static bool mobile_dock_pointer(App *a, bool down, int x, int y) {
    int along = mobile_dock.column ? y : x, across = mobile_dock.column ? x : y;
    if (mobile_dock.dragging) {
        if (down) {
            uint64_t now = a->now;
            if (now > mobile_dock.last_t) {
                float velocity = (float)(mobile_dock.last - along) / (float)(now - mobile_dock.last_t);
                mobile_dock.velocity = mobile_dock.velocity * .4f + velocity * .6f;
            }
            mobile_dock.last = along; mobile_dock.last_t = now;
            mobile_dock.scroll = mobile_dock.scroll0 + (float)(mobile_dock.at0 - along);
            a->dirty = true;
            return true;
        }
        a->pointer_down = false; mobile_dock.dragging = false;
        float most = (float)MAX(0, mobile_dock.content - mobile_dock.room);
        mobile_dock.scroll = CLAMP(mobile_dock.scroll, 0.f, most);
        if (a->now > mobile_dock.last_t + 80u) mobile_dock.velocity = 0.f;   /* the finger rested before it lifted */
        mobile_dock.fling_from = mobile_dock.scroll; mobile_dock.fling_velocity = CLAMP(mobile_dock.velocity, -4.f, 4.f);
        mobile_dock.fling_at = fabsf(mobile_dock.fling_velocity) > .05f ? (a->now ? a->now : 1) : 0;
        a->dirty = true;
        return true;
    }
    if (down && !a->pointer_down) {
        mobile_dock.armed = mobile_dock.content > mobile_dock.room && mobile_dock.strip.w > 0 && inside(mobile_dock.strip, x, y);
        if (mobile_dock.armed) {
            mobile_dock.at0 = mobile_dock.last = along; mobile_dock.across0 = across;
            mobile_dock.scroll0 = mobile_dock.scroll; mobile_dock.fling_at = 0;
            mobile_dock.last_t = a->now; mobile_dock.velocity = 0.f;
        }
        return false;
    }
    if (!down) { mobile_dock.armed = false; return false; }
    if (!mobile_dock.armed || !a->pointer_down) return false;
    int moved = abs(along - mobile_dock.at0), aside = abs(across - mobile_dock.across0);
    if (moved > MOBILE_DOCK_SLOP && moved > aside) {
        mobile_dock.armed = false; mobile_dock.dragging = true;
        a->pressed_action = 0;
        mobile_dock.at0 = mobile_dock.last = along; mobile_dock.last_t = a->now;
        a->dirty = true;
        return true;
    }
    if (aside > 2 * MOBILE_DOCK_SLOP) mobile_dock.armed = false;
    return false;
}

static bool mobile_dock_animating(const App *a) {
    (void)a;
    return mobile_dock.fling_at != 0;
}

static bool mobile_dock_wheel(App *a, int notches) {
    if (mobile_dock.content <= mobile_dock.room || !a->mouse_shown || !inside(mobile_dock.strip, a->mouse_x, a->mouse_y)) return false;
    mobile_dock.fling_at = 0;
    mobile_dock.scroll = CLAMP(mobile_dock.scroll + (float)(notches * MOBILE_DOCK_SLOT_LP), 0.f, (float)(mobile_dock.content - mobile_dock.room));
    a->dirty = true;
    return true;
}

static void mobile_dock_hold(App *a, int slot, bool focus) {
    MobileDock d;
    mobile_dock_collect(&d);
    if (slot < 0 || slot >= d.count) return;
    copy(mobile_dock.held, sizeof(mobile_dock.held), d.apps[slot].app);
    mobile_dock.held_focus = focus;
    a->dirty = true;
}

/* What only time can tell: a finger resting on an application's icon asks for its windows. */
static void mobile_dock_tick(App *a) {
    mobile_dock_icons_tick(a);
    if (!desktop_mobile_session || !a->pointer_down || a->scroll_moved || a->hold_felt_at == a->pressed_at) return;
    int id = a->pressed_action;
    if (id < D_DOCK_APP || id >= D_DOCK_APP + MOBILE_DOCK_APPS || a->now < a->pressed_at + MOBILE_DOCK_HOLD_MS) return;
    a->hold_felt_at = a->pressed_at; a->pressed_action = 0;
    haptic(a, 2);
    mobile_dock_hold(a, id - D_DOCK_APP, false);
}

/* Up on a focused icon (Left in the column) stands its windows above it, as a hold does. */
static bool mobile_dock_key_press(App *a, uint32_t key, bool pressed_now) {
    int slot = mobile_dock_focus_slot(a);
    if (slot < 0 || mobile_dock_popup_open() || key != (mobile_dock.column ? KEY_RIGHT : KEY_UP)) return false;
    if (pressed_now) mobile_dock_hold(a, slot, true);
    return true;
}

static bool mobile_dock_action(App *a, int id) {
    if (id >= D_DOCK_WINDOW && id < D_DOCK_WINDOW + MOBILE_DOCK_CARDS) {
        uint32_t window = mobile_dock.window_ids[id - D_DOCK_WINDOW];
        mobile_dock_dismiss_popup(a);
        (void)wayland_window_activate_id(window);
        return true;
    }
    if (id >= D_DOCK_CLOSE && id < D_DOCK_CLOSE + MOBILE_DOCK_CARDS) {
        (void)wayland_window_close_id(mobile_dock.window_ids[id - D_DOCK_CLOSE]);
        a->dirty = true;
        return true;
    }
    if (id == D_DOCK_SCRIM || ((id == A_BACK || id == A_NAV_BACK) && mobile_dock_popup_open())) {
        mobile_dock_dismiss_popup(a);
        return true;
    }
    if (id >= D_DOCK_APP && id < D_DOCK_APP + MOBILE_DOCK_APPS) {
        uint32_t window = mobile_dock.app_ids[id - D_DOCK_APP];
        mobile_dock_dismiss_popup(a);
        (void)wayland_window_activate_id(window);
        return true;
    }
    /* anything else leaves the cards: the bar's own keys, a gesture, a page opened from elsewhere */
    if (mobile_dock_popup_open() && !(id >= A_KB_KEY && id < A_KB_KEY + 128)) mobile_dock_dismiss_popup(a);
    return false;
}

#endif
