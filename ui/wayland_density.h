/* SPDX-License-Identifier: MIT
 * The canvas density of a Mainline Shell session, chosen once before any canvas
 * buffer exists (native_canvas.h). A layout unit is 1.5 canvas pixels, the
 * density every page was tuned on; on outputs of scale 2 that canvas was
 * stretched by 4/3 and text, icons and edges came out soft. A session whose
 * every output has a scale of 1.75 or more now draws 2 canvas pixels to the
 * unit, so the canvas lands on the output's own pixels. Any output below 1.75
 * keeps the 1.5x canvas, which 1x and 1.5x outputs show exactly as before.
 *
 *   MAINLINE_SHELL_CANVAS_DENSITY=1.5|2  forces one;
 *   a mobile session uses its output's exact scale in the supported 1–2 range.
 *   MAINLINE_SHELL_MOBILE_SCALE supplies a fallback if the compositor does not
 *   advertise output management. The canvas allocation keeps its initial
 *   density for the renderer's life.
 */
#ifndef MAINLINE_WAYLAND_DENSITY_H
#define MAINLINE_WAYLAND_DENSITY_H
#include <wayland-client.h>
#include "wlr-output-management-client-protocol.h"

enum { DENSITY_PROBE_HEADS = 16 };
typedef struct { bool enabled; double scale; char name[64]; } DensityHead;
typedef struct {
    struct zwlr_output_manager_v1 *manager;
    struct zwlr_output_head_v1 *proxies[DENSITY_PROBE_HEADS];
    DensityHead heads[DENSITY_PROBE_HEADS];
    int count;
    bool done;
} DensityProbe;

static void density_head_name(void *data, struct zwlr_output_head_v1 *head, const char *name)
{ (void)head; DensityHead *h = data; snprintf(h->name, sizeof(h->name), "%s", name ? name : ""); }
static void density_head_description(void *data, struct zwlr_output_head_v1 *head, const char *text)
{ (void)data; (void)head; (void)text; }
static void density_head_size(void *data, struct zwlr_output_head_v1 *head, int32_t width, int32_t height)
{ (void)data; (void)head; (void)width; (void)height; }
/* Modes get no listener: their events are dropped. */
static void density_head_mode(void *data, struct zwlr_output_head_v1 *head, struct zwlr_output_mode_v1 *mode)
{ (void)data; (void)head; (void)mode; }
static void density_head_enabled(void *data, struct zwlr_output_head_v1 *head, int32_t enabled)
{ (void)head; ((DensityHead *)data)->enabled = enabled != 0; }
static void density_head_current_mode(void *data, struct zwlr_output_head_v1 *head, struct zwlr_output_mode_v1 *mode)
{ (void)data; (void)head; (void)mode; }
static void density_head_position(void *data, struct zwlr_output_head_v1 *head, int32_t x, int32_t y)
{ (void)data; (void)head; (void)x; (void)y; }
static void density_head_transform(void *data, struct zwlr_output_head_v1 *head, int32_t transform)
{ (void)data; (void)head; (void)transform; }
static void density_head_scale(void *data, struct zwlr_output_head_v1 *head, wl_fixed_t scale)
{ (void)head; ((DensityHead *)data)->scale = wl_fixed_to_double(scale); }
static void density_head_finished(void *data, struct zwlr_output_head_v1 *head)
{ (void)head; ((DensityHead *)data)->enabled = false; }
static const struct zwlr_output_head_v1_listener density_head_listener = {
    .name = density_head_name, .description = density_head_description, .physical_size = density_head_size,
    .mode = density_head_mode, .enabled = density_head_enabled, .current_mode = density_head_current_mode,
    .position = density_head_position, .transform = density_head_transform, .scale = density_head_scale,
    .finished = density_head_finished,
};

static void density_manager_head(void *data, struct zwlr_output_manager_v1 *manager, struct zwlr_output_head_v1 *head)
{
    (void)manager;
    DensityProbe *probe = data;
    if (probe->count >= DENSITY_PROBE_HEADS) { zwlr_output_head_v1_destroy(head); return; }
    int n = probe->count++;
    probe->heads[n] = (DensityHead){ false, 1.0, "" };
    probe->proxies[n] = head;
    zwlr_output_head_v1_add_listener(head, &density_head_listener, &probe->heads[n]);
}
static void density_manager_done(void *data, struct zwlr_output_manager_v1 *manager, uint32_t serial)
{ (void)manager; (void)serial; ((DensityProbe *)data)->done = true; }
static void density_manager_finished(void *data, struct zwlr_output_manager_v1 *manager)
{ (void)manager; ((DensityProbe *)data)->done = true; }
static const struct zwlr_output_manager_v1_listener density_manager_listener = {
    .head = density_manager_head, .done = density_manager_done, .finished = density_manager_finished,
};

static void density_global(void *data, struct wl_registry *registry, uint32_t name, const char *interface, uint32_t version)
{
    (void)version;
    DensityProbe *probe = data;
    if (!probe->manager && !strcmp(interface, zwlr_output_manager_v1_interface.name)) {
        probe->manager = wl_registry_bind(registry, name, &zwlr_output_manager_v1_interface, 1);
        zwlr_output_manager_v1_add_listener(probe->manager, &density_manager_listener, probe);
    }
}
static void density_global_remove(void *data, struct wl_registry *registry, uint32_t name)
{ (void)data; (void)registry; (void)name; }
static const struct wl_registry_listener density_registry_listener = {
    .global = density_global, .global_remove = density_global_remove,
};

/* The smallest scale of the enabled outputs (or of the one named OUTPUT), or 0 when they cannot be read. */
static double density_output_scale(const char *output)
{
    const char *socket = getenv("WAYLAND_DISPLAY");
    if (!socket || !*socket) return 0;
    struct wl_display *display = wl_display_connect(NULL);
    if (!display) return 0;
    DensityProbe probe = {0};
    struct wl_registry *registry = wl_display_get_registry(display);
    wl_registry_add_listener(registry, &density_registry_listener, &probe);
    for (int round = 0; round < 4 && !probe.done; round++)
        if (wl_display_roundtrip(display) < 0) break;
    double least = 0;
    if (probe.done)
        for (int n = 0; n < probe.count; n++)
            if (probe.heads[n].enabled && (!output || !strcmp(output, probe.heads[n].name)) &&
                (least == 0 || probe.heads[n].scale < least)) least = probe.heads[n].scale;
    for (int n = 0; n < probe.count; n++) zwlr_output_head_v1_destroy(probe.proxies[n]);
    if (probe.manager) zwlr_output_manager_v1_destroy(probe.manager);
    wl_registry_destroy(registry);
    wl_display_disconnect(display);
    return least;
}

/* OUTPUT: a renderer for one output (--chrome) draws at that output's density; NULL: every output's least. */
static void canvas_choose_density_for(const char *output)
{
    const char *forced = getenv("MAINLINE_SHELL_CANVAS_DENSITY"), *profile = getenv("MAINLINE_SHELL_SESSION_PROFILE");
    const char *mobile = getenv("MAINLINE_SHELL_MOBILE_SCALE");
    const bool phone = profile && !strcmp(profile, "mobile");
    int scale = CANVAS_SCALE_REFERENCE;
    const char *why = "default";
    if (forced && *forced) {
        scale = strtod(forced, NULL) >= 1.75 ? 2 * CANVAS_SCALE_ONE : CANVAS_SCALE_REFERENCE;
        why = "MAINLINE_SHELL_CANVAS_DENSITY";
    } else {
        double reported = density_output_scale(output);
        if (reported > 0) {
            scale = phone ? (int)lround(CLAMP(reported, 1., 2.) * CANVAS_SCALE_ONE) :
                    reported >= 1.75 ? 2 * CANVAS_SCALE_ONE : CANVAS_SCALE_REFERENCE;
            why = "outputs";
        } else if (phone && mobile && *mobile) {
            scale = CLAMP(atoi(mobile), 1, 2) * CANVAS_SCALE_ONE;
            why = "MAINLINE_SHELL_MOBILE_SCALE";
        }
    }
    canvas_set_density(scale);
    if (scale != CANVAS_SCALE_REFERENCE || phone)
        fprintf(stderr, "mainline-shell: canvas density %.*fx (%s)\n",
                scale % (CANVAS_SCALE_ONE / 2) ? 2 : 1, (double)canvas_unit, why);
}
static __attribute__((unused)) void canvas_choose_density(void) { canvas_choose_density_for(NULL); }
#endif
