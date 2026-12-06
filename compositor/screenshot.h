/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_SCREENSHOT_H
#define MAINLINE_SCREENSHOT_H

/* Capture the compositor's committed scene, including its material pass, not
 * a second independent render. The attach-render lock prevents scan-out from
 * bypassing the scene and is released on completion, output loss or locking. */
static void cancel_screenshot(struct mainline_server *server) {
	struct mainline_output *output = server->screenshot_output;
	server->screenshot_output = NULL;
	if (output) wlr_output_lock_attach_render(output->wlr_output, false);
}

static void capture_output(struct mainline_server *server) {
	if (server->locked || server->screenshot_output) return;
	struct mainline_output *output = preferred_output(server);
	const char *runtime = getenv("XDG_RUNTIME_DIR");
	if (!output || !runtime || runtime[0] != '/' || !output->wlr_output->enabled) return;
	struct wlr_scene_output *scene = wlr_scene_get_scene_output(server->scene, output->wlr_output);
	if (!scene) return;
	server->screenshot_output = output;
	wlr_output_lock_attach_render(output->wlr_output, true);
	wlr_damage_ring_add_whole(&scene->damage_ring);
	wlr_output_schedule_frame(output->wlr_output);
}

static bool screenshot_png(struct mainline_server *server, struct wlr_output *output,
		const uint8_t *pixels, int width, int height) {
	const char *runtime = getenv("XDG_RUNTIME_DIR");
	char path[4096], finished[4096];
	if (!runtime || runtime[0] != '/' || !output->name || strchr(output->name, '/')) return false;
	int length = snprintf(path, sizeof(path), "%s/mainline-screenshot-%s-XXXXXX", runtime, output->name);
	if (length < 0 || (size_t)length + sizeof(".png") > sizeof(path)) return false;
	int fd = mkstemp(path);
	if (fd < 0) return false;
	FILE *file = fdopen(fd, "wb");
	if (!file) {
		close(fd);
		unlink(path);
		return false;
	}
	png_image image = {0};
	image.version = PNG_IMAGE_VERSION;
	image.width = width;
	image.height = height;
	image.format = PNG_FORMAT_RGBA;
	/* libpng writes a lossless, native-resolution image. */
	bool ok = png_image_write_to_stdio(&image, file, 0, pixels, 0, NULL) != 0;
	png_image_free(&image);
	if (fclose(file) != 0) ok = false;
	if (ok && !server->locked) {
		snprintf(finished, sizeof(finished), "%s.png", path);
		if (rename(path, finished) == 0) {
			wlr_log(WLR_INFO, "Saved local screenshot %s", finished);
			return true;
		}
	}
	unlink(path);
	return false;
}

static void screenshot_commit(struct wl_listener *listener, void *data) {
	struct mainline_output *output = wl_container_of(listener, output, screenshot_commit);
	struct mainline_server *server = output->server;
	const struct wlr_output_event_commit *event = data;
	if (server->trace_rotation && (event->state->committed & WLR_OUTPUT_STATE_BUFFER)) {
		fprintf(stderr, "rotation output output=%s commit=%u at=%lld.%09ld transform=%d cover=%s\n",
			output->wlr_output->name, output->wlr_output->commit_seq,
			(long long)event->when.tv_sec, event->when.tv_nsec, output->wlr_output->transform,
			output->rotation_snapshot ? "preview" : output->rotation_cover ? "fallback" : "none");
	}
	if (server->screenshot_output != output) return;
	if (server->locked || !output->wlr_output->enabled) {
		cancel_screenshot(server);
		return;
	}
	if (!(event->state->committed & WLR_OUTPUT_STATE_BUFFER) || !event->state->buffer) return;
	struct wlr_buffer *buffer = event->state->buffer;
	int w = buffer->width, h = buffer->height;
	if (w <= 0 || h <= 0 || w > 16384 || h > 16384 ||
			(size_t)w * h > 64u * 1024u * 1024u) {
		cancel_screenshot(server);
		return;
	}
	uint8_t *pixels = malloc((size_t)w * h * 4);
	struct wlr_texture *texture = pixels ? wlr_texture_from_buffer(server->renderer, buffer) : NULL;
	bool ok = texture && wlr_texture_read_pixels(texture, &(struct wlr_texture_read_pixels_options){
		.data = pixels, .format = DRM_FORMAT_ABGR8888, .stride = (uint32_t)w * 4,
	});
	if (texture) wlr_texture_destroy(texture);
	cancel_screenshot(server);
	if (ok) {
		/* Scan-out buffers are in the output's native orientation; screenshots
		 * use the logical orientation, at physical pixel density. */
		enum wl_output_transform transform = output->wlr_output->transform;
		int width = transform & 1 ? h : w, height = transform & 1 ? w : h;
		uint8_t *oriented = transform == WL_OUTPUT_TRANSFORM_NORMAL ? pixels : malloc((size_t)w * h * 4);
		if (oriented) {
			for (int y = 0; y < h; y++) {
				for (int x = 0; x < w; x++) {
					size_t src = ((size_t)y * w + x) * 4;
					size_t dst = src;
					if (oriented != pixels) {
						struct wlr_box from = {x, y, 1, 1}, to;
						wlr_box_transform(&to, &from, transform, w, h);
						dst = ((size_t)to.y * width + to.x) * 4;
						memcpy(oriented + dst, pixels + src, 3);
					}
					oriented[dst + 3] = 255;
				}
			}
			ok = screenshot_png(server, output->wlr_output, oriented, width, height);
			if (oriented != pixels) free(oriented);
		} else ok = false;
	}
	free(pixels);
	if (!ok) wlr_log(WLR_ERROR, "Could not capture %s", output->wlr_output->name);
}

#endif
