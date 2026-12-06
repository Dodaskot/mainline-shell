/* SPDX-License-Identifier: MIT */
/* A synthetic touchscreen for the separate headless rotation test executable. */
#include <wlr/interfaces/wlr_touch.h>

static struct wlr_touch rotation_fixture_touch;
static const struct wlr_touch_impl rotation_fixture_impl = { .name = "Rotation test touchscreen" };

static int rotation_touch_fixture_read(int fd, uint32_t mask, void *data) {
	char buffer[256];
	ssize_t size = read(fd, buffer, sizeof(buffer) - 1);
	if (size <= 0) {
		return 0;
	}
	buffer[size] = '\0';
	char *rest;
	for (char *line = strtok_r(buffer, "\n", &rest); line; line = strtok_r(NULL, "\n", &rest)) {
		char action[8];
		double x, y;
		int fields = sscanf(line, "%7s %lf %lf", action, &x, &y);
		uint32_t time = (uint32_t)window_motion_clock();
		if (fields == 3 && strcmp(action, "down") == 0) {
			struct wlr_touch_down_event event = { &rotation_fixture_touch, time, 0, x, y };
			wl_signal_emit_mutable(&rotation_fixture_touch.events.down, &event);
		} else if (fields == 3 && strcmp(action, "motion") == 0) {
			struct wlr_touch_motion_event event = { &rotation_fixture_touch, time, 0, x, y };
			wl_signal_emit_mutable(&rotation_fixture_touch.events.motion, &event);
		} else if (fields == 1 && strcmp(action, "up") == 0) {
			struct wlr_touch_up_event event = { &rotation_fixture_touch, time, 0 };
			wl_signal_emit_mutable(&rotation_fixture_touch.events.up, &event);
		} else {
			continue;
		}
		wl_signal_emit_mutable(&rotation_fixture_touch.events.frame, &rotation_fixture_touch);
		fprintf(stderr, "rotation touch fixture %s\n", action);
	}
	return 0;
}

static void rotation_touch_fixture_init(struct mainline_server *server, struct wl_event_loop *loop) {
	const char *fifo = getenv("MAINLINE_TEST_ROTATION_TOUCH_FIFO");
	if (!server->testing || !fifo) {
		return;
	}
	int fd = open(fifo, O_RDWR | O_NONBLOCK | O_CLOEXEC);
	if (fd < 0 || !wl_event_loop_add_fd(loop, fd, WL_EVENT_READABLE, rotation_touch_fixture_read, NULL)) {
		perror("rotation test touchscreen");
		exit(1);
	}
	wlr_touch_init(&rotation_fixture_touch, &rotation_fixture_impl, "Rotation test touchscreen");
	add_touch_device(server, &rotation_fixture_touch.base);
	set_input_capabilities(server);
}
