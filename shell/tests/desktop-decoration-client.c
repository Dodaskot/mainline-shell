/* SPDX-License-Identifier: MIT */
/* Control configure acknowledgements and surface commits independently. */
#define _GNU_SOURCE
#include <stdbool.h>
#include <poll.h>
#include <signal.h>
#include <sys/signalfd.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include <wayland-client.h>
#include "xdg-shell-client.h"
#include "xdg-decoration-client.h"

struct client {
	struct wl_display *display;
	struct wl_compositor *compositor;
	struct wl_shm *shm;
	struct xdg_wm_base *wm;
	struct zxdg_decoration_manager_v1 *manager;
	struct wl_surface *surface;
	struct xdg_surface *xdg;
	struct xdg_toplevel *toplevel;
	struct zxdg_toplevel_decoration_v1 *decoration;
	uint32_t serial, mode;
	int width, height;
	int min_width, min_height;
	bool stripes, alternate;
};

static void global(void *data, struct wl_registry *registry, uint32_t name,
		const char *interface, uint32_t version) {
	struct client *client = data;
	if (!strcmp(interface, wl_compositor_interface.name)) {
		client->compositor = wl_registry_bind(registry, name, &wl_compositor_interface, 4);
	} else if (!strcmp(interface, wl_shm_interface.name)) {
		client->shm = wl_registry_bind(registry, name, &wl_shm_interface, 1);
	} else if (!strcmp(interface, xdg_wm_base_interface.name)) {
		uint32_t supported = client->min_width ? 2 : 1;
		client->wm = wl_registry_bind(registry, name, &xdg_wm_base_interface, version < supported ? version : supported);
	} else if (!strcmp(interface, zxdg_decoration_manager_v1_interface.name)) {
		client->manager = wl_registry_bind(registry, name, &zxdg_decoration_manager_v1_interface, 1);
	}
}

static void global_remove(void *data, struct wl_registry *registry, uint32_t name) {
}

static const struct wl_registry_listener registry_listener = {
	.global = global, .global_remove = global_remove,
};

static void shell_ping(void *data, struct xdg_wm_base *wm, uint32_t serial) {
	xdg_wm_base_pong(wm, serial);
}

static const struct xdg_wm_base_listener shell_listener = {.ping = shell_ping};

static void surface_configure(void *data, struct xdg_surface *surface, uint32_t serial) {
	struct client *client = data;
	client->serial = serial;
}

static const struct xdg_surface_listener surface_listener = {.configure = surface_configure};

static void toplevel_configure(void *data, struct xdg_toplevel *toplevel, int32_t width,
		int32_t height, struct wl_array *states) {
	struct client *client = data;
	if (width > 0) client->width = width < client->min_width ? client->min_width : width;
	if (height > 0) client->height = height < client->min_height ? client->min_height : height;
}

static void toplevel_close(void *data, struct xdg_toplevel *toplevel) {
	puts("close");
}

static const struct xdg_toplevel_listener toplevel_listener = {
	.configure = toplevel_configure, .close = toplevel_close,
};

static void decoration_configure(void *data, struct zxdg_toplevel_decoration_v1 *decoration,
		uint32_t mode) {
	struct client *client = data;
	client->mode = mode;
}

static const struct zxdg_toplevel_decoration_v1_listener decoration_listener = {
	.configure = decoration_configure,
};

static void buffer_release(void *data, struct wl_buffer *buffer) {
	wl_buffer_destroy(buffer);
}

static const struct wl_buffer_listener buffer_listener = {.release = buffer_release};

static bool paint(struct client *client) {
	int width = client->width, height = client->height, stride = width * 4;
	size_t bytes = (size_t)stride * height;
	int fd = memfd_create("mainline-decoration", MFD_CLOEXEC);
	if (fd < 0) {
		perror("memfd_create");
		return false;
	}
	if (ftruncate(fd, bytes) < 0) {
		perror("ftruncate");
		close(fd);
		return false;
	}
	uint32_t *pixels = mmap(NULL, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	if (pixels == MAP_FAILED) {
		perror("mmap");
		close(fd);
		return false;
	}
	for (int y = 0; y < height; ++y) {
		uint32_t color = client->mode != ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE && y < 22
			? 0xff236487 : 0xffe6def0;
		for (int x = 0; x < width; ++x) {
			static const uint32_t palettes[2][2] = {
				{0xff0a2ea3, 0xffeb141a}, {0xff14cc24, 0xffd9b312},
			};
			pixels[(size_t)y * width + x] = client->stripes ? palettes[client->alternate][(x / 8) % 2] : color;
		}
	}
	struct wl_shm_pool *pool = wl_shm_create_pool(client->shm, fd, bytes);
	struct wl_buffer *buffer = wl_shm_pool_create_buffer(pool, 0, width, height, stride, WL_SHM_FORMAT_XRGB8888);
	wl_buffer_add_listener(buffer, &buffer_listener, NULL);
	wl_shm_pool_destroy(pool);
	munmap(pixels, bytes);
	close(fd);
	xdg_surface_set_window_geometry(client->xdg, 0, 0, width, height);
	wl_surface_attach(client->surface, buffer, 0, 0);
	wl_surface_damage_buffer(client->surface, 0, 0, width, height);
	wl_surface_commit(client->surface);
	return true;
}

static void state(struct client *client) {
	printf("mode=%u size=%dx%d serial=%u\n", client->mode, client->width, client->height, client->serial);
}

static bool sync_state(struct client *client) {
	/* xdg-shell defers configure delivery to an idle callback. */
	return wl_display_roundtrip(client->display) >= 0 && wl_display_roundtrip(client->display) >= 0;
}

/* A repainting ordinary client underneath the glass in the compositor regressions. */
static int run_stripes(struct client *client) {
	sigset_t signals;
	sigemptyset(&signals);
	sigaddset(&signals, SIGUSR1);
	if (sigprocmask(SIG_BLOCK, &signals, NULL) < 0) return 1;
	int signal_fd = signalfd(-1, &signals, SFD_CLOEXEC);
	if (signal_fd < 0) return 1;
	struct pollfd fds[] = {{wl_display_get_fd(client->display), POLLIN, 0}, {signal_fd, POLLIN, 0}};
	for (;;) {
		if (client->serial) {
			xdg_surface_ack_configure(client->xdg, client->serial);
			client->serial = 0;
			if (!paint(client)) return 1;
		}
		if (wl_display_flush(client->display) < 0 || poll(fds, 2, -1) < 0) return 1;
		if (fds[0].revents && wl_display_dispatch(client->display) < 0) return 1;
		if (fds[1].revents & POLLIN) {
			struct signalfd_siginfo event;
			if (read(signal_fd, &event, sizeof(event)) != sizeof(event)) return 1;
			client->alternate = !client->alternate;
			if (!paint(client)) return 1;
		}
	}
}

int main(int argc, char **argv) {
	struct client client = {.width = 440, .height = 220};
	if (argc == 3 && !strcmp(argv[1], "--stripes")) {
		client.stripes = true;
		client.width = 1100; client.height = 900;
	} else if (argc == 3) {
		client.min_width = client.width = atoi(argv[1]);
		client.min_height = client.height = atoi(argv[2]);
		if (client.width < 1 || client.width > 2048 || client.height < 1 || client.height > 2048) return 2;
	} else if (argc != 1) {
		return 2;
	}
	client.display = wl_display_connect(NULL);
	if (!client.display) return 1;
	struct wl_registry *registry = wl_display_get_registry(client.display);
	wl_registry_add_listener(registry, &registry_listener, &client);
	if (!sync_state(&client) || !client.compositor || !client.shm || !client.wm || !client.manager) return 1;
	xdg_wm_base_add_listener(client.wm, &shell_listener, &client);
	client.surface = wl_compositor_create_surface(client.compositor);
	client.xdg = xdg_wm_base_get_xdg_surface(client.wm, client.surface);
	xdg_surface_add_listener(client.xdg, &surface_listener, &client);
	client.toplevel = xdg_surface_get_toplevel(client.xdg);
	xdg_toplevel_add_listener(client.toplevel, &toplevel_listener, &client);
	xdg_toplevel_set_title(client.toplevel, client.stripes ? "Backdrop fixture" : "Configure and commit");
	xdg_toplevel_set_app_id(client.toplevel, client.stripes ? "org.example.GlassFixture" : "mainline.test.decoration-fixture");
	if (client.min_width) xdg_toplevel_set_min_size(client.toplevel, client.min_width, client.min_height);
	client.decoration = zxdg_decoration_manager_v1_get_toplevel_decoration(client.manager, client.toplevel);
	zxdg_toplevel_decoration_v1_add_listener(client.decoration, &decoration_listener, &client);
	if (client.stripes) {
		zxdg_toplevel_decoration_v1_set_mode(client.decoration, ZXDG_TOPLEVEL_DECORATION_V1_MODE_CLIENT_SIDE);
		if (!strcmp(argv[2], "maximized")) xdg_toplevel_set_maximized(client.toplevel);
	}
	if (client.min_width) zxdg_toplevel_decoration_v1_set_mode(client.decoration, ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE);
	wl_surface_commit(client.surface);
	setvbuf(stdout, NULL, _IOLBF, 0);
	if (!sync_state(&client)) return 1;
	if (client.stripes) return run_stripes(&client);
	state(&client);
	char line[64];
	while (fgets(line, sizeof(line), stdin)) {
		int min_width, min_height;
		if (!strcmp(line, "server\n")) {
			zxdg_toplevel_decoration_v1_set_mode(client.decoration, ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE);
		} else if (!strcmp(line, "client\n")) {
			zxdg_toplevel_decoration_v1_set_mode(client.decoration, ZXDG_TOPLEVEL_DECORATION_V1_MODE_CLIENT_SIDE);
		} else if (!strcmp(line, "unset\n")) {
			zxdg_toplevel_decoration_v1_unset_mode(client.decoration);
		} else if (!strcmp(line, "ack\n")) {
			if (!client.serial) return 2;
			xdg_surface_ack_configure(client.xdg, client.serial);
			client.serial = 0;
		} else if (!strcmp(line, "paint\n")) {
			if (!paint(&client)) return 3;
		} else if (!strcmp(line, "destroy\n")) {
			zxdg_toplevel_decoration_v1_destroy(client.decoration);
			client.decoration = NULL;
			client.mode = ZXDG_TOPLEVEL_DECORATION_V1_MODE_CLIENT_SIDE;
		} else if (sscanf(line, "minimum %d %d", &min_width, &min_height) == 2) {
			if (min_width < 1 || min_width > 2048 || min_height < 1 || min_height > 2048) return 2;
			client.min_width = min_width;
			client.min_height = min_height;
			xdg_toplevel_set_min_size(client.toplevel, min_width, min_height);
			wl_surface_commit(client.surface);
		} else if (strcmp(line, "sync\n")) {
			return 2;
		}
		if (!sync_state(&client)) return 1;
		state(&client);
	}
	if (client.decoration) zxdg_toplevel_decoration_v1_destroy(client.decoration);
	xdg_toplevel_destroy(client.toplevel);
	xdg_surface_destroy(client.xdg);
	wl_surface_destroy(client.surface);
	zxdg_decoration_manager_v1_destroy(client.manager);
	xdg_wm_base_destroy(client.wm);
	wl_compositor_destroy(client.compositor);
	wl_shm_destroy(client.shm);
	wl_registry_destroy(registry);
	sync_state(&client);
	wl_display_disconnect(client.display);
	return 0;
}
