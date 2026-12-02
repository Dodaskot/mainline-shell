/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_DESKTOP_WINDOW_LIGHT_H
#define MAINLINE_DESKTOP_WINDOW_LIGHT_H

#include "mainline-window-light-v1.client.h"

typedef struct {
    struct mainline_window_light_manager_v1 *manager;
    struct mainline_window_light_feedback_v1 *feedback;
    bool eligible, active;
    uint64_t sampled_at, updated_at;
    unsigned settle_ms;
    float target_azimuth, target_height;
    float azimuth, height;
} DesktopWindowLight;

static void desktop_window_light_motion(void *data, struct mainline_window_light_feedback_v1 *feedback,
        wl_fixed_t x, wl_fixed_t y, wl_fixed_t velocity_x, wl_fixed_t velocity_y, uint32_t settle_time) {
    (void)feedback;
    DesktopWindowLight *light = data;
    uint64_t now = milliseconds();
    if (!light->active) light->updated_at = now;
    light->active = true;
    light->sampled_at = now;
    light->settle_ms = settle_time < 100 ? 100 : settle_time > 450 ? 450 : settle_time;
    float azimuth = 22.f * wl_fixed_to_double(x) + 16.f * wl_fixed_to_double(velocity_x);
    float height = -8.f * wl_fixed_to_double(y) - 10.f * wl_fixed_to_double(velocity_y);
    light->target_azimuth = fmaxf(-33.f, fminf(33.f, azimuth));
    light->target_height = fmaxf(-13.f, fminf(13.f, height));
    if (shell_profile.enabled) {
        fprintf(stderr, "shell-profile window-light sample_ms=%" PRIu64 " x=%.3f y=%.3f vx=%.3f vy=%.3f settle_ms=%u\n",
            now, wl_fixed_to_double(x), wl_fixed_to_double(y),
            wl_fixed_to_double(velocity_x), wl_fixed_to_double(velocity_y), light->settle_ms);
    }
}

static void desktop_window_light_reset(void *data, struct mainline_window_light_feedback_v1 *feedback) {
    (void)feedback;
    DesktopWindowLight *light = data;
    light->sampled_at = 0;
}

static const struct mainline_window_light_feedback_v1_listener desktop_window_light_listener = {
    .motion = desktop_window_light_motion,
    .reset = desktop_window_light_reset,
};

static void desktop_window_light_attach(DesktopWindowLight *light, struct wl_surface *surface) {
    if (!light->manager || light->feedback) return;
    light->feedback = mainline_window_light_manager_v1_get_feedback(light->manager, surface);
    if (light->feedback) {
        mainline_window_light_feedback_v1_add_listener(light->feedback, &desktop_window_light_listener, light);
    }
}

static void desktop_window_light_tick(App *a, DesktopWindowLight *light) {
    if (!light->active) return;
    uint64_t now = milliseconds();
    uint64_t age = now - light->sampled_at;
    bool rest = !light->sampled_at || age >= light->settle_ms ||
        glass_light.style != GLASS_REAL || !glass_theme_profile();
    if (rest) {
        light->active = false;
        light->azimuth = light->height = 0.f;
        if (shell_profile.enabled) {
            fprintf(stderr, "shell-profile window-light rest_ms=%" PRIu64 "\n", now);
        }
    } else {
        unsigned hold = 28;
        float progress = age > hold ? (float)(age - hold) / (float)(light->settle_ms - hold) : 0.f;
        float remaining = 1.f - progress * progress * (3.f - 2.f * progress);
        float follow = fminf(1.f, (float)(now - light->updated_at) / 42.f);
        light->azimuth += follow * (light->target_azimuth * remaining - light->azimuth);
        light->height += follow * (light->target_height * remaining - light->height);
        light->updated_at = now;
    }
    unsigned before = glass_live.stamp;
    glass_live_update(glass_light.azimuth + light->azimuth, glass_light.height + light->height, glass_light.power, rest);
    if (glass_live.stamp != before) {
        if (gg.ready && gg_mode && gg_synced) gg_light_dirty = true;
        else a->dirty = true;
    }
}

static void desktop_window_light_close(DesktopWindowLight *light) {
    if (light->feedback) mainline_window_light_feedback_v1_destroy(light->feedback);
    if (light->manager) mainline_window_light_manager_v1_destroy(light->manager);
}

#endif
