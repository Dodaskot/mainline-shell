/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_IDLE_PARENT_WAYLAND_H
#define MAINLINE_IDLE_PARENT_WAYLAND_H

#include "idle-inhibit-v1.client.h"

/* A nested Wayland output owns a parent wl_surface. Hold the corresponding
 * output there as well as in this session while it presents inhibited video. */
static void parent_idle_output(struct mainline_output *output, bool hold) {
	struct mainline_server *server = output->server;
	if (hold && !output->parent_inhibitor && server->parent_idle_manager &&
			output->wlr_output->backend == server->parent_idle_backend) {
		struct wl_surface *surface = wlr_wl_output_get_surface(output->wlr_output);
		if (surface) {
			output->parent_inhibitor = zwp_idle_inhibit_manager_v1_create_inhibitor(
				server->parent_idle_manager, surface);
		}
	} else if (!hold && output->parent_inhibitor) {
		zwp_idle_inhibitor_v1_destroy(output->parent_inhibitor);
		output->parent_inhibitor = NULL;
	} else {
		return;
	}
	wl_display_flush(wlr_wl_backend_get_remote_display(server->parent_idle_backend));
}

static void parent_idle_manager_clear(struct mainline_server *server) {
	if (!server->parent_idle_manager) return;
	struct mainline_output *output;
	wl_list_for_each(output, &server->outputs, link) {
		if (!output->parent_inhibitor) continue;
		zwp_idle_inhibitor_v1_destroy(output->parent_inhibitor);
		output->parent_inhibitor = NULL;
	}
	zwp_idle_inhibit_manager_v1_destroy(server->parent_idle_manager);
	server->parent_idle_manager = NULL;
	server->parent_idle_name = 0;
}

static void parent_idle_global(void *data, struct wl_registry *registry, uint32_t name,
		const char *interface, uint32_t version) {
	struct mainline_server *server = data;
	if (server->parent_idle_manager || strcmp(interface, zwp_idle_inhibit_manager_v1_interface.name)) return;
	server->parent_idle_manager = wl_registry_bind(registry, name, &zwp_idle_inhibit_manager_v1_interface, 1);
	if (!server->parent_idle_manager) return;
	server->parent_idle_name = name;
	mainline_idle_update_inhibition(server);
}

static void parent_idle_global_remove(void *data, struct wl_registry *registry, uint32_t name) {
	struct mainline_server *server = data;
	if (name == server->parent_idle_name) parent_idle_manager_clear(server);
}

static const struct wl_registry_listener parent_idle_listener = {
	.global = parent_idle_global,
	.global_remove = parent_idle_global_remove,
};

static void parent_idle_detach(struct wl_listener *listener, void *data) {
	struct mainline_server *server = wl_container_of(listener, server, parent_idle_destroy);
	parent_idle_manager_clear(server);
	wl_registry_destroy(server->parent_idle_registry);
	wl_list_remove(&server->parent_idle_destroy.link);
	server->parent_idle_registry = NULL;
	server->parent_idle_backend = NULL;
}

static void parent_idle_attach(struct mainline_output *output) {
	struct mainline_server *server = output->server;
	if (server->parent_idle_backend || !wlr_output_is_wl(output->wlr_output)) return;
	struct wlr_backend *backend = output->wlr_output->backend;
	struct wl_display *display = wlr_wl_backend_get_remote_display(backend);
	struct wl_registry *registry = wl_display_get_registry(display);
	if (!registry) return;
	server->parent_idle_registry = registry;
	server->parent_idle_backend = backend;
	server->parent_idle_destroy.notify = parent_idle_detach;
	wl_signal_add(&backend->events.destroy, &server->parent_idle_destroy);
	wl_registry_add_listener(registry, &parent_idle_listener, server);
	wl_display_flush(display);
}

#endif
