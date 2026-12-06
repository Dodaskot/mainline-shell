/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_WINDOW_DECORATION_H
#define MAINLINE_WINDOW_DECORATION_H

#include "../ui/theme_file_format.h"

#include <drm_fourcc.h>
#include <fontconfig/fontconfig.h>
#include <librsvg/rsvg.h>
#include <pango/pangocairo.h>
#include <wlr/interfaces/wlr_buffer.h>

enum {
	CAPTION_HEIGHT = 38,
	CAPTION_BUTTON_WIDTH = 32,
	CAPTION_BUTTON_HEIGHT = 26,
	CAPTION_SPACING = 4,
	CAPTION_MARGIN = 7,
	CAPTION_GRIP = 5,
	CAPTION_TOOLTIP_HEIGHT = 28,
	CAPTION_TOOLTIP_DELAY_MS = 525,
	CAPTION_RENDER_LIMIT = 8192,
	CAPTION_TITLE_LIMIT = 4096,
};

struct caption_buffer {
	struct wlr_buffer base;
	cairo_surface_t *image;
};

static void caption_buffer_destroy(struct wlr_buffer *base) {
	struct caption_buffer *buffer = wl_container_of(base, buffer, base);
	cairo_surface_destroy(buffer->image);
	free(buffer);
}

static bool caption_buffer_read(struct wlr_buffer *base, uint32_t flags,
		void **data, uint32_t *format, size_t *stride) {
	if (flags & WLR_BUFFER_DATA_PTR_ACCESS_WRITE) {
		return false;
	}
	struct caption_buffer *buffer = wl_container_of(base, buffer, base);
	*data = cairo_image_surface_get_data(buffer->image);
	*format = DRM_FORMAT_ARGB8888;
	*stride = cairo_image_surface_get_stride(buffer->image);
	return true;
}

static void caption_buffer_end_read(struct wlr_buffer *base) {
}

static const struct wlr_buffer_impl caption_buffer_impl = {
	.destroy = caption_buffer_destroy,
	.begin_data_ptr_access = caption_buffer_read,
	.end_data_ptr_access = caption_buffer_end_read,
};

static bool window_decoration_owns_buffer(const struct wlr_buffer *buffer) {
	return buffer && buffer->impl == &caption_buffer_impl;
}

static struct caption_buffer *caption_buffer_create(int width, int height) {
	struct caption_buffer *buffer = calloc(1, sizeof(*buffer));
	if (!buffer) {
		return NULL;
	}
	buffer->image = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height);
	if (cairo_surface_status(buffer->image) != CAIRO_STATUS_SUCCESS) {
		cairo_surface_destroy(buffer->image);
		free(buffer);
		return NULL;
	}
	wlr_buffer_init(&buffer->base, &caption_buffer_impl, width, height);
	return buffer;
}

static bool caption_theme_file(const char *code, struct caption_palette *palette) {
	ThemeFileHeader header;
	size_t length = strlen(code);
	if (length < 3 || length >= sizeof(header.code) ||
			strspn(code, "abcdefghijklmnopqrstuvwxyz0123456789-") != length) {
		return false;
	}
	char relative[sizeof(header.code) + sizeof("themes/.theme")], path[PATH_MAX];
	snprintf(relative, sizeof(relative), "themes/%s.theme", code);
	if (!window_config_path(path, relative)) {
		return false;
	}
	int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
	if (fd < 0) {
		return false;
	}
	struct stat stat;
	bool loaded = fstat(fd, &stat) == 0 && S_ISREG(stat.st_mode) &&
		read(fd, &header, sizeof(header)) == (ssize_t)sizeof(header);
	close(fd);
	if (!loaded || memcmp(header.magic, THEME_FILE_MAGIC, sizeof(header.magic)) || !(header.flags & THEME_FLAG_UI)) {
		return false;
	}
	for (size_t i = 0; i < sizeof(header.colors) / sizeof(*header.colors); ++i) {
		if (header.colors[i] > 0xffffff) {
			return false;
		}
	}
	*palette = (struct caption_palette){
		.text = header.colors[THEME_FILE_TEXT], .accent = header.colors[THEME_FILE_ACCENT],
		.glass = header.colors[THEME_FILE_PANEL2], .shade = header.colors[THEME_FILE_PANEL],
		.rim = header.colors[THEME_FILE_EDGE],
	};
	return true;
}

static struct caption_palette caption_palette(void) {
	static const struct {
		const char *name;
		struct caption_palette colors;
	} themes[] = {
		{"graphite", {0xf4f5f7, 0xff9a4b, 0x2c3037, 0x14161b, 0x646871, true}},
		{"daylight", {0x1c1c2e, 0x4a41e4, 0xeee9fc, 0xcedef3, 0x9b9bb6, true}},
		{"aurora", {0xeff7ff, 0x50e5df, 0x173a53, 0x22164b, 0x60859f, true}},
		{"amoled", {0xf5f5f5, 0x4ae6d6, 0x161d1e, 0x040506, 0x566665, true}},
	};
	struct caption_palette palette = themes[0].colors;
	json_object *settings = window_motion_config("settings.json"), *value;
	if (json_object_object_get_ex(settings, "theme", &value) && json_object_is_type(value, json_type_string)) {
		const char *name = json_object_get_string(value);
		size_t i = 0;
		for (; i < sizeof(themes) / sizeof(themes[0]); ++i) {
			if (!strcmp(name, themes[i].name)) {
				palette = themes[i].colors;
				break;
			}
		}
		if (i == sizeof(themes) / sizeof(themes[0])) {
			caption_theme_file(name, &palette);
		}
	}
	palette.translucent = !json_object_object_get_ex(settings, "effects", &value) ||
			!json_object_is_type(value, json_type_int) || json_object_get_int(value) > 0;
	json_object_put(settings);
	return palette;
}

#define CAPTION_RGB(color) (((color) >> 16) & 255) / 255.0, (((color) >> 8) & 255) / 255.0, ((color) & 255) / 255.0

static void caption_rounded_rect(cairo_t *cr, double x, double y, double w, double h, double r) {
	cairo_new_sub_path(cr);
	cairo_arc(cr, x + w - r, y + r, r, -1.57079633, 0);
	cairo_arc(cr, x + w - r, y + h - r, r, 0, 1.57079633);
	cairo_arc(cr, x + r, y + h - r, r, 1.57079633, 3.14159265);
	cairo_arc(cr, x + r, y + r, r, 3.14159265, 4.71238898);
	cairo_close_path(cr);
}

static double caption_button_width(int width) {
	return width < 3 * CAPTION_BUTTON_WIDTH + 2 * CAPTION_SPACING + 2 * CAPTION_MARGIN
		? (width - 2 * CAPTION_MARGIN - 2 * CAPTION_SPACING) / 3.0 : CAPTION_BUTTON_WIDTH;
}

static double caption_button_x(int width, enum caption_target target) {
	return width - CAPTION_MARGIN -
		(CAPTION_TARGET_CLOSE - target + 1) * (caption_button_width(width) + CAPTION_SPACING) + CAPTION_SPACING;
}

/* Mainline Soft Glass caption artwork and the Mainline Luma face (ui/materials, installed in
 * materials/ beside the compositor). The compact glass of the exact device size replaces the
 * vector glyph; a missing file keeps the vector. MAINLINE_MATERIAL_ASSETS=off keeps both. */
static const char *caption_material_root(void) {
	static bool resolved;
	static char root[PATH_MAX];
	if (resolved) {
		return root[0] ? root : NULL;
	}
	resolved = true;
	const char *forced = getenv("MAINLINE_MATERIAL_ASSETS");
	char self[PATH_MAX] = "", candidates[3][PATH_MAX];
	if (forced && *forced) {
		if (forced[0] == '/' && strlen(forced) < sizeof(root)) {
			snprintf(root, sizeof(root), "%s", forced);
		}
		return root[0] ? root : NULL;
	}
	ssize_t length = readlink("/proc/self/exe", self, sizeof(self) - 1);
	self[length > 0 ? length : 0] = 0;
	char *slash = strrchr(self, '/');
	if (slash) {
		*slash = 0;
	}
	const char *library = getenv("MAINLINE_SHELL_LIBDIR");
	snprintf(candidates[0], PATH_MAX, "%s/materials", library && library[0] == '/' ? library : "/nonexistent");
	snprintf(candidates[1], PATH_MAX, "%s/materials", self);
	snprintf(candidates[2], PATH_MAX, "%s/../ui/materials", self);
	for (int i = 0; i < 3; ++i) {
		struct stat status;
		if (candidates[i][0] == '/' && !stat(candidates[i], &status) && S_ISDIR(status.st_mode)) {
			memcpy(root, candidates[i], sizeof(root));
			root[sizeof(root) - 1] = 0;
			return root;
		}
	}
	snprintf(root, sizeof(root), "%s", "/usr/lib/mainline-shell/materials");
	return root;
}

static const char *caption_family(void) {
	static int registered = -1;
	if (registered < 0) {
		registered = 0;
		const char *root = caption_material_root();
		static const char *const files[] = {"MainlineLuma-Regular.ttf", "MainlineLuma-Semibold.ttf"};
		for (size_t i = 0; root && i < sizeof(files) / sizeof(files[0]); ++i) {
			char path[PATH_MAX];
			if (snprintf(path, sizeof(path), "%s/fonts/%s", root, files[i]) < (int)sizeof(path) &&
					!access(path, R_OK) && FcConfigAppFontAddFile(NULL, (const FcChar8 *)path)) {
				registered = 1;
			}
		}
	}
	return registered ? "Mainline Luma, Sans" : "Sans";
}

/* On light captions the glass is deepened, channel^1.6, as in the renderer and the GTK chrome. */
static void caption_material_deepen(cairo_surface_t *surface) {
	const char *value = getenv("MAINLINE_MATERIAL_DEEPEN");
	if (value && !strcmp(value, "0")) {
		return;
	}
	cairo_surface_flush(surface);
	uint8_t *data = cairo_image_surface_get_data(surface);
	int stride = cairo_image_surface_get_stride(surface), size = cairo_image_surface_get_width(surface);
	for (int y = 0; y < size; ++y) {
		uint32_t *row = (uint32_t *)(data + (size_t)y * stride);
		for (int x = 0; x < size; ++x) {
			uint32_t pixel = row[x], alpha = pixel >> 24, out = pixel & 0xff000000u;
			for (int shift = 0; alpha && shift <= 16; shift += 8) {
				double straight = (double)((pixel >> shift) & 255u) / alpha;
				out |= (uint32_t)lround(pow(straight > 1 ? 1 : straight, 1.6) * alpha) << shift;
			}
			row[x] = out;
		}
	}
	cairo_surface_mark_dirty(surface);
}

/* The PC tint, as the renderer's (ui/mainline_material_native.h): the pack's alpha and its glass
 * shading, each pixel's light over the artwork's mean light, on the theme accent's hue. Darker
 * glass shades the accent, highlights lift it up to 60% towards white. MAINLINE_MATERIAL_TINT=0
 * and the phone's session keep the pack's colours. */
static bool caption_material_tinted(void) {
	const char *value = getenv("MAINLINE_MATERIAL_TINT"), *profile = getenv("MAINLINE_SHELL_SESSION_PROFILE");
	return !(value && !strcmp(value, "0")) && !(profile && !strcmp(profile, "mobile"));
}

static void caption_material_tint(cairo_surface_t *surface, uint32_t tint) {
	cairo_surface_flush(surface);
	uint8_t *data = cairo_image_surface_get_data(surface);
	int stride = cairo_image_surface_get_stride(surface), size = cairo_image_surface_get_width(surface);
	uint64_t sum = 0, count = 0;
	for (int y = 0; y < size; ++y) {
		const uint32_t *row = (const uint32_t *)(data + (size_t)y * stride);
		for (int x = 0; x < size; ++x) {
			uint32_t pixel = row[x], alpha = pixel >> 24;
			if (alpha < 128) {
				continue;
			}
			uint32_t red = (pixel >> 16 & 255u) * 255u / alpha, green = (pixel >> 8 & 255u) * 255u / alpha,
				blue = (pixel & 255u) * 255u / alpha;
			sum += (red * 54u + green * 183u + blue * 19u) >> 8;
			++count;
		}
	}
	uint32_t mean = count ? (uint32_t)(sum / count) : 128u;
	mean = mean ? mean : 1u;
	for (int y = 0; y < size; ++y) {
		uint32_t *row = (uint32_t *)(data + (size_t)y * stride);
		for (int x = 0; x < size; ++x) {
			uint32_t pixel = row[x], alpha = pixel >> 24;
			if (!alpha) {
				continue;
			}
			uint32_t red = MIN(255u, (pixel >> 16 & 255u) * 255u / alpha),
				green = MIN(255u, (pixel >> 8 & 255u) * 255u / alpha), blue = MIN(255u, (pixel & 255u) * 255u / alpha);
			uint32_t light = (red * 54u + green * 183u + blue * 19u) >> 8, out = alpha << 24;
			uint32_t lift = light > mean ? MIN(255u, (light - mean) * 255u * 3u / (mean * 2u)) * 60u / 100u : 0;
			for (int shift = 0; shift <= 16; shift += 8) {
				uint32_t channel = tint >> shift & 255u;
				channel = light <= mean ? channel * light / mean : channel + (255u - channel) * lift / 255u;
				out |= (channel * alpha / 255u) << shift;
			}
			row[x] = out;
		}
	}
	cairo_surface_mark_dirty(surface);
}

static cairo_surface_t *caption_canonical_artwork(const char *root, const char *name, int pixels) {
	char path[PATH_MAX];
	int length = snprintf(path, sizeof(path), "%s/icons/scalable/svg/%s.svg", root, name);
	if (length < 0 || (size_t)length >= sizeof(path)) return NULL;
	RsvgHandle *geometry = rsvg_handle_new_from_file(path, NULL);
	if (!geometry) return NULL;
	cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, pixels, pixels);
	cairo_t *cr = cairo_create(surface);
	const RsvgRectangle viewport = {0, 0, pixels, pixels};
	bool ok = rsvg_handle_render_document(geometry, cr, &viewport, NULL) &&
		cairo_status(cr) == CAIRO_STATUS_SUCCESS;
	cairo_destroy(cr);
	g_object_unref(geometry);
	if (ok) return surface;
	cairo_surface_destroy(surface);
	return NULL;
}

static cairo_surface_t *caption_material(enum caption_target target, bool maximized, int pixels, bool light,
		uint32_t tint) {
	static const char *const names[] = {"gtk-caption-minimize", "gtk-caption-maximize", "gtk-caption-close"};
	static struct { const char *name; int pixels; bool light; uint32_t tint; cairo_surface_t *surface; } cache[24];
	static size_t next;
	const char *name = target == CAPTION_TARGET_MAXIMIZE && maximized ? "gtk-caption-restore" :
		names[target == CAPTION_TARGET_MINIMIZE ? 0 : target == CAPTION_TARGET_MAXIMIZE ? 1 : 2];
	tint = caption_material_tinted() ? tint | 0xff000000u : 0;
	for (size_t i = 0; i < sizeof(cache) / sizeof(*cache); ++i) {
		if (cache[i].name == name && cache[i].pixels == pixels && cache[i].light == light && cache[i].tint == tint) {
			return cache[i].surface;
		}
	}
	const char *root = caption_material_root();
	char path[PATH_MAX];
	if (!root || pixels < 1 || pixels > 512) return NULL;
	cairo_surface_t *surface = caption_canonical_artwork(root, name, pixels);
	if (!surface &&
			snprintf(path, sizeof(path), "%s/icons/compact/png/%d/%s.png", root, pixels, name) < (int)sizeof(path) &&
			!access(path, R_OK)) {
		surface = cairo_image_surface_create_from_png(path);
		if (cairo_surface_status(surface) != CAIRO_STATUS_SUCCESS ||
				cairo_image_surface_get_width(surface) != pixels || cairo_image_surface_get_height(surface) != pixels) {
			cairo_surface_destroy(surface);
			surface = NULL;
		} else if (tint && cairo_image_surface_get_format(surface) == CAIRO_FORMAT_ARGB32) {
			caption_material_tint(surface, tint);
		} else if (light && cairo_image_surface_get_format(surface) == CAIRO_FORMAT_ARGB32) {
			caption_material_deepen(surface);
		}
	}
	size_t slot = next++ % (sizeof(cache) / sizeof(*cache));
	if (cache[slot].surface) cairo_surface_destroy(cache[slot].surface);
	cache[slot] = (typeof(cache[0])){name, pixels, light, tint, surface};
	return surface;
}

/* The glass caption glyph in a GLYPH-point box at the current origin, on whole device pixels. */
static bool caption_material_glyph(cairo_t *cr, enum caption_target target, bool maximized, double glyph,
		double alpha, bool light, uint32_t tint) {
	double x = 0, y = 0, size = glyph, unused = 0;
	cairo_user_to_device(cr, &x, &y);
	cairo_user_to_device_distance(cr, &size, &unused);
	cairo_surface_t *surface = caption_material(target, maximized, (int)lround(size), light, tint);
	if (!surface) {
		return false;
	}
	cairo_save(cr);
	cairo_identity_matrix(cr);
	cairo_set_source_surface(cr, surface, round(x), round(y));
	cairo_paint_with_alpha(cr, alpha);
	cairo_restore(cr);
	return true;
}

static void caption_glyph(cairo_t *cr, enum caption_target target, bool maximized) {
	switch (target) {
	case CAPTION_TARGET_MINIMIZE:
		cairo_move_to(cr, 12, 5); cairo_line_to(cr, 12, 14);
		cairo_move_to(cr, 8, 11); cairo_line_to(cr, 12, 15); cairo_line_to(cr, 16, 11);
		cairo_move_to(cr, 6, 19.5); cairo_line_to(cr, 18, 19.5);
		break;
	case CAPTION_TARGET_MAXIMIZE:
		if (maximized) {
			cairo_move_to(cr, 5, 5); cairo_line_to(cr, 10, 10);
			cairo_move_to(cr, 6, 10); cairo_line_to(cr, 10, 10); cairo_line_to(cr, 10, 6);
			cairo_move_to(cr, 19, 19); cairo_line_to(cr, 14, 14);
			cairo_move_to(cr, 18, 14); cairo_line_to(cr, 14, 14); cairo_line_to(cr, 14, 18);
		} else {
			cairo_move_to(cr, 14, 5); cairo_line_to(cr, 19, 5); cairo_line_to(cr, 19, 10);
			cairo_move_to(cr, 19, 5); cairo_line_to(cr, 14, 10);
			cairo_move_to(cr, 10, 19); cairo_line_to(cr, 5, 19); cairo_line_to(cr, 5, 14);
			cairo_move_to(cr, 5, 19); cairo_line_to(cr, 10, 14);
		}
		break;
	case CAPTION_TARGET_CLOSE:
		cairo_move_to(cr, 6.5, 6.5); cairo_line_to(cr, 17.5, 17.5);
		cairo_move_to(cr, 17.5, 6.5); cairo_line_to(cr, 6.5, 17.5);
		break;
	default:
		return;
	}
	cairo_set_line_width(cr, 1.7);
	cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
	cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
	cairo_stroke(cr);
}

static void caption_paint_button(cairo_t *cr, const struct caption_palette *palette,
		int width, enum caption_target target, const struct caption_visual *visual) {
	double w = caption_button_width(width), x = caption_button_x(width, target);
	double y = (CAPTION_HEIGHT - CAPTION_BUTTON_HEIGHT) / 2.0;
	if (w <= 4) {
		return;
	}
	bool hover = visual->hovered == target;
	bool pushed = hover && visual->pressed == target;
	bool close_hot = hover && target == CAPTION_TARGET_CLOSE;
	double radius = w < 16 ? w / 3 : 7;
	/* Hovered controls glow instead of gaining an outline; Close glows in an even red tint,
	   never a dark gradient (2026-12-03, the owner). */
	uint32_t glow = close_hot ? 0xff4b5e : palette->accent;
	if (hover) {
		for (int ring = 4; ring >= 1; ring--) {
			double spread = ring * (pushed ? 1.6 : 1.3);
			caption_rounded_rect(cr, x - spread, y - spread, w + 2 * spread, CAPTION_BUTTON_HEIGHT + 2 * spread,
				radius + spread);
			cairo_set_source_rgba(cr, CAPTION_RGB(glow), (close_hot ? .10 : .07) * (5 - ring) / 4.0);
			cairo_fill(cr);
		}
	}
	uint32_t top = close_hot ? (pushed ? 0xffbfc6 : 0xffd7dc) : palette->glass;
	uint32_t bottom = close_hot ? top : palette->shade;
	uint32_t ink = close_hot ? (pushed ? 0xa00f25 : 0xc4192f) : palette->text;
	cairo_pattern_t *shine = cairo_pattern_create_linear(0, y, w / 4, y + CAPTION_BUTTON_HEIGHT);
	cairo_pattern_add_color_stop_rgba(shine, 0, CAPTION_RGB(top), close_hot ? .97 : palette->translucent ? .76 : 1);
	cairo_pattern_add_color_stop_rgba(shine, 1, CAPTION_RGB(bottom), close_hot ? .97 : palette->translucent ? .64 : 1);
	caption_rounded_rect(cr, x + .5, y + .5, w - 1, CAPTION_BUTTON_HEIGHT - 1, radius);
	cairo_set_source(cr, shine);
	cairo_fill_preserve(cr);
	cairo_pattern_destroy(shine);
	if (hover && !close_hot) {
		cairo_set_source_rgba(cr, 1, 1, 1, pushed ? .10 : .28);
		cairo_fill_preserve(cr);
	}
	cairo_new_path(cr);
	if (palette->translucent && !close_hot) {
		cairo_pattern_t *rim = cairo_pattern_create_linear(0, y, 0, y + CAPTION_BUTTON_HEIGHT);
		cairo_pattern_add_color_stop_rgba(rim, 0, 1, 1, 1, .64);
		cairo_pattern_add_color_stop_rgba(rim, .48, 1, 1, 1, .18);
		cairo_pattern_add_color_stop_rgba(rim, 1, CAPTION_RGB(palette->accent), .32);
		caption_rounded_rect(cr, x+.75, y+.75, w-1.5, CAPTION_BUTTON_HEIGHT-1.5, radius);
		cairo_set_line_width(cr, 1.5);
		cairo_set_source(cr, rim);
		cairo_stroke(cr);
		cairo_pattern_destroy(rim);
	}
	if (visual->keyboard_focus == target && w > 8) {
		caption_rounded_rect(cr, x + 2.5, y + 2.5, w - 5, CAPTION_BUTTON_HEIGHT - 5, radius - 1);
		cairo_set_source_rgb(cr, CAPTION_RGB(ink));
		cairo_set_line_width(cr, 1.5);
		cairo_stroke(cr);
	}

	cairo_move_to(cr, x + radius, y + 1.5);
	cairo_line_to(cr, x + w - radius, y + 1.5);
	cairo_set_source_rgba(cr, 1, 1, 1, pushed ? .08 : .26);
	cairo_stroke(cr);
	double glyph = w < 22 ? w : 22;
	cairo_save(cr);
	cairo_translate(cr, x + (w - glyph) / 2,
		y + (CAPTION_BUTTON_HEIGHT - glyph) / 2 + (pushed ? 1 : 0));
	uint32_t face = palette->glass;
	bool light = ((face >> 16 & 255) * 299 + (face >> 8 & 255) * 587 + (face & 255) * 114) / 1000 > 140;
	if (!caption_material_glyph(cr, target, visual->maximized, glyph,
			visual->focused || hover ? 1 : .86, light, close_hot ? ink : palette->accent)) {
		cairo_scale(cr, glyph / 24, glyph / 24);
		cairo_set_source_rgba(cr, CAPTION_RGB(ink), visual->focused || hover ? 1 : .86);
		caption_glyph(cr, target, visual->maximized);
	}
	cairo_restore(cr);
	if (palette->translucent && !close_hot) {
		cairo_pattern_t *cover = cairo_pattern_create_linear(0, y, w / 4, y + CAPTION_BUTTON_HEIGHT);
		cairo_pattern_add_color_stop_rgba(cover, 0, CAPTION_RGB(top), .19);
		cairo_pattern_add_color_stop_rgba(cover, 1, CAPTION_RGB(bottom), .04);
		caption_rounded_rect(cr, x+2.5, y+2.5, w-5, CAPTION_BUTTON_HEIGHT-5, radius-1);
		cairo_set_source(cr, cover);
		cairo_fill(cr);
		cairo_pattern_destroy(cover);
	}
}

static void caption_title(cairo_t *cr, const char *title, double width, uint32_t ink, bool focused) {
	if (!title || !*title || width < 12) {
		return;
	}
	char *text = g_utf8_make_valid(title, strnlen(title, CAPTION_TITLE_LIMIT));
	const char *family = caption_family();  /* registers the face before the first layout */
	PangoLayout *layout = pango_cairo_create_layout(cr);
	PangoFontDescription *font = pango_font_description_new();
	pango_font_description_set_family(font, family);
	pango_font_description_set_weight(font, PANGO_WEIGHT_SEMIBOLD);
	pango_font_description_set_absolute_size(font, 13 * PANGO_SCALE);
	pango_layout_set_font_description(layout, font);
	pango_layout_set_text(layout, text, -1);
	pango_layout_set_width(layout, (int)(width * PANGO_SCALE));
	pango_layout_set_single_paragraph_mode(layout, TRUE);
	pango_layout_set_ellipsize(layout, PANGO_ELLIPSIZE_END);
	int height;
	pango_layout_get_pixel_size(layout, NULL, &height);
	cairo_move_to(cr, 13, (CAPTION_HEIGHT - height) / 2.0);
	cairo_set_source_rgba(cr, CAPTION_RGB(ink), focused ? 1 : .85);
	/* The renders' window titles are bold (about 700) and Luma stops at Semibold: its outline is
	 * filled and stroked round at 3.5% of the size, as the renderer's headings (ui/desktop_text.h). */
	pango_cairo_layout_path(cr, layout);
	cairo_set_line_width(cr, .035 * 13);
	cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
	cairo_fill_preserve(cr);
	cairo_stroke(cr);
	pango_font_description_free(font);
	g_object_unref(layout);
	g_free(text);
}

static struct caption_buffer *caption_paint(struct mainline_toplevel *window,
		const struct caption_visual *visual, struct caption_palette palette) {
	int width = visual->width;
	int pixels = width > CAPTION_RENDER_LIMIT / visual->scale
		? CAPTION_RENDER_LIMIT : width * visual->scale;
	struct caption_buffer *buffer = caption_buffer_create(pixels, CAPTION_HEIGHT * visual->scale);
	if (!buffer) {
		return NULL;
	}
	cairo_t *cr = cairo_create(buffer->image);
	cairo_scale(cr, (double)pixels / width, visual->scale);
	cairo_pattern_t *glass = cairo_pattern_create_linear(0, 0, 0, CAPTION_HEIGHT);
	cairo_pattern_add_color_stop_rgba(glass, 0, CAPTION_RGB(palette.glass), palette.translucent ? .80 : 1);
	cairo_pattern_add_color_stop_rgba(glass, .47, CAPTION_RGB(palette.glass), palette.translucent ? .72 : 1);
	cairo_pattern_add_color_stop_rgba(glass, 1, CAPTION_RGB(palette.shade), palette.translucent ? .86 : 1);
	cairo_set_source(cr, glass);
	cairo_paint(cr);
	cairo_pattern_destroy(glass);
	cairo_set_line_width(cr, 1);
	cairo_rectangle(cr, .5, .5, width - 1, CAPTION_HEIGHT - 1);
	cairo_set_source_rgba(cr, CAPTION_RGB(palette.rim), visual->focused ? .84 : .54);
	cairo_stroke(cr);
	cairo_move_to(cr, 1, 1.5);
	cairo_line_to(cr, width - 1, 1.5);
	cairo_set_source_rgba(cr, 1, 1, 1, visual->focused ? .32 : .15);
	cairo_stroke(cr);
	caption_title(cr, window_title(window),
		caption_button_x(width, CAPTION_TARGET_MINIMIZE) - 25, palette.text, visual->focused);
	for (enum caption_target target = CAPTION_TARGET_MINIMIZE; target <= CAPTION_TARGET_CLOSE; ++target) {
		caption_paint_button(cr, &palette, width, target, visual);
	}
	cairo_destroy(cr);
	cairo_surface_flush(buffer->image);
	return buffer;
}

static int window_decoration_height(const struct mainline_toplevel *window) {
	return window->server_decoration ? CAPTION_HEIGHT : 0;
}

static void window_decoration_keep_visible(struct mainline_toplevel *window) {
	if (!window_decoration_height(window) || !window->output || window->maximized || window->fullscreen) {
		return;
	}
	struct wlr_scene_node *node = &window->scene_tree->node;
	int top = window->output->usable.y + CAPTION_HEIGHT;
	if (node->y < top) {
		window_set_position(window, node->x, top);
	}
}

static int window_decoration_configure_height(const struct mainline_toplevel *window) {
#ifdef MAINLINE_HAS_XWAYLAND
	if (window->x11) {
		return window_decoration_height(window);
	}
#endif
	return window->decoration &&
		window->decoration->scheduled_mode == WLR_XDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE
		? CAPTION_HEIGHT : 0;
}

static bool caption_accepts_input(struct wlr_scene_buffer *buffer, double *sx, double *sy) {
	return true;
}

static bool caption_activate(struct mainline_toplevel *window, enum caption_target target) {
	if (window->server->locked || !workspace_window_visible(window)) {
		return false;
	}
	switch (target) {
	case CAPTION_TARGET_MINIMIZE:
		set_window_minimized(window, true);
		return true;
	case CAPTION_TARGET_MAXIMIZE:
		window_state(window, !window->maximized, false, NULL);
		return true;
	case CAPTION_TARGET_CLOSE:
		request_window_close(window);
		return true;
	default:
		return false;
	}
}

static void window_decoration_draw_at(struct mainline_toplevel *window, bool refresh, int width) {
	struct mainline_server *server = window->server;
	if (!window_decoration_height(window) || window->fullscreen ||
			!window->surface || !window->surface->mapped) {
		if (window->caption) {
			wlr_scene_node_set_enabled(&window->caption->node, false);
		}
		return;
	}
	if (!width) {
		width = window_geometry(window).width;
	}
	if (width <= 0) {
		return;
	}

	float output_scale = window->output ? window->output->wlr_output->scale : 1;
	struct caption_visual visual = {
		.width = width,
		.scale = output_scale <= 1 ? 1 : output_scale <= 2 ? 2 : 3,
		.focused = server->seat->keyboard_state.focused_surface == window->surface,
		.maximized = window->maximized,
		.hovered = server->caption_hover == window ? server->caption_hover_target : CAPTION_TARGET_NONE,
		.pressed = server->caption_press == window ? server->caption_press_target : CAPTION_TARGET_NONE,
		.keyboard_focus = caption_accessibility_focused(window),
	};
	const struct caption_visual *old = &window->caption_visual;
	if (!window->caption || refresh ||
			old->width != visual.width || old->scale != visual.scale || old->focused != visual.focused ||
			old->maximized != visual.maximized || old->hovered != visual.hovered || old->pressed != visual.pressed ||
			old->keyboard_focus != visual.keyboard_focus) {
		if (!window->geometry_motion || !window->caption || refresh) {
			window->caption_colors = caption_palette();
		}
		struct caption_buffer *buffer = caption_paint(window, &visual, window->caption_colors);
		if (!buffer) {
			return;
		}
		if (window->caption) {
			wlr_scene_buffer_set_buffer(window->caption, &buffer->base);
		} else {
			window->caption = wlr_scene_buffer_create(window->scene_tree, &buffer->base);
			if (window->caption) {
				window->caption->point_accepts_input = caption_accepts_input;
				wlr_scene_node_set_position(&window->caption->node, 0, -CAPTION_HEIGHT);
				wlr_scene_node_lower_to_bottom(&window->caption->node);
			}
		}
		wlr_buffer_drop(&buffer->base);
		if (!window->caption) {
			return;
		}
		wlr_scene_buffer_set_dest_size(window->caption, width, CAPTION_HEIGHT);
		window->caption_visual = visual;
	}
	wlr_scene_node_set_enabled(&window->caption->node, true);
}

static void window_decoration_draw(struct mainline_toplevel *window, bool refresh) {
	int width = window->geometry_motion ? window_geometry_shown(window).width : 0;
	window_decoration_draw_at(window, refresh, width);
}

static bool window_decoration_sync_mode(struct mainline_toplevel *window) {
	bool enabled = window->decoration &&
		window->decoration->current.mode == WLR_XDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE;
	bool changed = enabled != window->server_decoration;
	window->server_decoration = enabled;
	return changed;
}

static void window_decoration_protocol_detach(struct mainline_toplevel *window) {
	if (window->decoration) {
		wl_list_remove(&window->decoration_mode.link);
		wl_list_remove(&window->decoration_destroy.link);
		window->decoration = NULL;
	}
}

static void window_decoration_protocol_destroy(struct wl_listener *listener, void *data) {
	struct mainline_toplevel *window = wl_container_of(listener, window, decoration_destroy);
	/* The next surface commit applies the implicit return to client-side decorations. */
	window_decoration_protocol_detach(window);
}

static void window_decoration_configure(struct mainline_toplevel *window) {
	struct wlr_xdg_toplevel_decoration_v1 *decoration = window->decoration;
	if (!decoration || !decoration->toplevel->base->initialized) {
		return;
	}
	enum wlr_xdg_toplevel_decoration_v1_mode mode = decoration->requested_mode;
	if (mode != WLR_XDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE) {
		mode = WLR_XDG_TOPLEVEL_DECORATION_V1_MODE_CLIENT_SIDE;
	}
	wlr_xdg_toplevel_decoration_v1_set_mode(decoration, mode);
	update_window_layout(window);
}

static void window_decoration_request_mode(struct wl_listener *listener, void *data) {
	struct mainline_toplevel *window = wl_container_of(listener, window, decoration_mode);
	window_decoration_configure(window);
}

static void window_decoration_new(struct wl_listener *listener, void *data) {
	struct wlr_xdg_toplevel_decoration_v1 *decoration = data;
	struct wlr_scene_tree *tree = decoration->toplevel->base->data;
	if (!tree) {
		return;
	}
	struct mainline_toplevel *window = tree->node.data;
	window->decoration = decoration;
	window->decoration_mode.notify = window_decoration_request_mode;
	wl_signal_add(&decoration->events.request_mode, &window->decoration_mode);
	window->decoration_destroy.notify = window_decoration_protocol_destroy;
	wl_signal_add(&decoration->events.destroy, &window->decoration_destroy);
	window_decoration_configure(window);
}

static void window_decoration_focus(struct mainline_server *server, struct wlr_surface *surface) {
	struct wlr_xdg_toplevel *xdg = surface ? wlr_xdg_toplevel_try_from_wlr_surface(surface) : NULL;
	struct wlr_scene_tree *tree = xdg ? xdg->base->data : NULL;
	if (tree && tree->node.data) {
		window_decoration_draw(tree->node.data, false);
	}
#ifdef MAINLINE_HAS_XWAYLAND
	if (surface && !xdg && server->xwayland) {
		struct mainline_toplevel *window;
		wl_list_for_each(window, &server->toplevels, link) {
			if (window->x11 && window->surface == surface) {
				window_decoration_draw(window, false);
				break;
			}
		}
	}
#endif
}

static struct mainline_toplevel *window_decoration_at(struct mainline_server *server,
		enum caption_target *target) {
	*target = CAPTION_TARGET_NONE;
	if (server->locked || !server->new_decoration.notify) {
		return NULL;
	}
	double sx, sy;
	struct window_geometry_mapping scale;
	struct wlr_scene_node *node = window_geometry_node_at(server,
		server->cursor->x, server->cursor->y, &sx, &sy, &scale);
	if (!node || node->type != WLR_SCENE_NODE_BUFFER ||
			wlr_scene_buffer_from_node(node)->point_accepts_input != caption_accepts_input) {
		return NULL;
	}
	struct mainline_toplevel *window = node->parent->node.data;
	int width = (int)lround(window->caption_visual.width / scale.x);
	sx /= scale.x;
	*target = CAPTION_TARGET_MOVE;
	if (!window->maximized && !window->snap && sy < CAPTION_GRIP) {
		*target = sx < 12 ? CAPTION_TARGET_RESIZE_NW : sx >= width - 12 ? CAPTION_TARGET_RESIZE_NE : CAPTION_TARGET_RESIZE_N;
	}
	double top = (CAPTION_HEIGHT - CAPTION_BUTTON_HEIGHT) / 2.0;
	double button_width = caption_button_width(width);
	if (button_width > 4 && sy >= top && sy < top + CAPTION_BUTTON_HEIGHT) {
		for (enum caption_target button = CAPTION_TARGET_MINIMIZE; button <= CAPTION_TARGET_CLOSE; ++button) {
			double x = caption_button_x(width, button);
			if (sx >= x && sx < x + button_width) {
				*target = button;
				break;
			}
		}
	}
	return window;
}

static bool caption_tooltip_accepts_input(struct wlr_scene_buffer *buffer, double *sx, double *sy) {
	return false;
}

static void window_decoration_clear_tooltip(struct mainline_server *server) {
	if (server->caption_tooltip_timer) {
		wl_event_source_timer_update(server->caption_tooltip_timer, 0);
	}
	if (server->caption_tooltip) {
		wlr_scene_node_destroy(&server->caption_tooltip->node);
		server->caption_tooltip = NULL;
	}
}

static void window_decoration_reload_theme(struct mainline_server *server) {
	struct caption_palette palette = caption_palette();
	struct mainline_toplevel *window;
	wl_list_for_each(window, &server->toplevels, link) {
		if (window->caption && memcmp(&window->caption_colors, &palette, sizeof(palette))) {
			if (window == server->caption_hover) {
				window_decoration_clear_tooltip(server);
			}
			window_decoration_draw(window, true);
		}
	}
}

static const char *caption_tooltip_label(struct mainline_toplevel *window, enum caption_target target) {
	json_object *settings = window_motion_config("settings.json"), *language;
	const char *locale = getenv("LANGUAGE");
	if (!locale || !*locale) {
		locale = getenv("LANG");
	}
	bool ukrainian = json_object_object_get_ex(settings, "language", &language)
		? json_object_get_int(language) == 1 : locale && strncmp(locale, "uk", 2) == 0;
	json_object_put(settings);
	switch (target) {
	case CAPTION_TARGET_MINIMIZE:
		return ukrainian ? "Згорнути" : "Minimize";
	case CAPTION_TARGET_MAXIMIZE:
		if (window->maximized) {
			return ukrainian ? "Відновити" : "Restore";
		}
		return ukrainian ? "Розгорнути" : "Maximize";
	case CAPTION_TARGET_CLOSE:
		return ukrainian ? "Закрити вікно" : "Close window";
	default:
		return NULL;
	}
}

static int caption_show_tooltip(void *data) {
	struct mainline_server *server = data;
	enum caption_target target;
	struct mainline_toplevel *window = window_decoration_at(server, &target);
	if (!window || window != server->caption_hover || target != server->caption_hover_target ||
			server->caption_input || !workspace_window_visible(window)) {
		return 0;
	}
	const char *label = caption_tooltip_label(window, target);
	if (!label) {
		return 0;
	}
	struct caption_palette palette = caption_palette();
	const char *family = caption_family();
	PangoContext *context = pango_font_map_create_context(pango_cairo_font_map_get_default());
	PangoLayout *layout = pango_layout_new(context);
	g_object_unref(context);
	PangoFontDescription *font = pango_font_description_new();
	pango_font_description_set_family(font, family);
	pango_font_description_set_absolute_size(font, 12 * PANGO_SCALE);
	pango_layout_set_font_description(layout, font);
	pango_font_description_free(font);
	pango_layout_set_text(layout, label, -1);
	int w, h;
	pango_layout_get_pixel_size(layout, &w, &h);
	w += 20;
	int scale = window->caption_visual.scale;
	struct caption_buffer *buffer = caption_buffer_create(w * scale, CAPTION_TOOLTIP_HEIGHT * scale);
	if (buffer) {
		cairo_t *cr = cairo_create(buffer->image);
		cairo_scale(cr, scale, scale);
		caption_rounded_rect(cr, .5, .5, w - 1, CAPTION_TOOLTIP_HEIGHT - 1, 6);
		cairo_set_source_rgb(cr, CAPTION_RGB(palette.shade));
		cairo_fill_preserve(cr);
		cairo_set_source_rgb(cr, CAPTION_RGB(palette.rim));
		cairo_set_line_width(cr, 1);
		cairo_stroke(cr);
		cairo_move_to(cr, 10, (CAPTION_TOOLTIP_HEIGHT - h) / 2.0);
		cairo_set_source_rgb(cr, CAPTION_RGB(palette.text));
		pango_cairo_show_layout(cr, layout);
		cairo_destroy(cr);
		cairo_surface_flush(buffer->image);

		server->caption_tooltip = wlr_scene_buffer_create(window->scene_tree, &buffer->base);
		wlr_buffer_drop(&buffer->base);
		if (server->caption_tooltip) {
			server->caption_tooltip->point_accepts_input = caption_tooltip_accepts_input;
			wlr_scene_buffer_set_dest_size(server->caption_tooltip, w, CAPTION_TOOLTIP_HEIGHT);
			int width = window->caption_visual.width;
			int x = caption_button_x(width, target) + caption_button_width(width) / 2 - w / 2;
			int limit = width > w ? width - w : 0;
			wlr_scene_node_set_position(&server->caption_tooltip->node,
				x < 0 ? 0 : x > limit ? limit : x, 6);
		}
	}
	g_object_unref(layout);
	return 0;
}

#undef CAPTION_RGB

static void window_decoration_init(struct mainline_server *server) {
	if (server->mobile) {
		return;
	}
	struct wlr_xdg_decoration_manager_v1 *manager = wlr_xdg_decoration_manager_v1_create(server->wl_display);
	if (manager) {
		server->new_decoration.notify = window_decoration_new;
		wl_signal_add(&manager->events.new_toplevel_decoration, &server->new_decoration);
		server->caption_tooltip_timer = wl_event_loop_add_timer(wl_display_get_event_loop(server->wl_display),
			caption_show_tooltip, server);
	}
}

static void window_decoration_hover(struct mainline_server *server,
		struct mainline_toplevel *window, enum caption_target target) {
	if (server->caption_hover == window && server->caption_hover_target == target) {
		return;
	}
	window_decoration_clear_tooltip(server);
	struct mainline_toplevel *old = server->caption_hover;
	server->caption_hover = window;
	server->caption_hover_target = target;
	if (old && old != window) {
		window_decoration_draw(old, false);
	}
	if (window) {
		window_decoration_draw(window, false);
	}
	if (server->caption_tooltip_timer && !server->caption_input && target >= CAPTION_TARGET_MINIMIZE) {
		wl_event_source_timer_update(server->caption_tooltip_timer, CAPTION_TOOLTIP_DELAY_MS);
	}
}

static void window_decoration_cancel(struct mainline_toplevel *window) {
	struct mainline_server *server = window->server;
	if (server->caption_press == window) {
		server->caption_press = NULL;
		server->caption_press_target = CAPTION_TARGET_NONE;
		window_decoration_draw(window, false);
	}
	if (server->caption_hover == window) {
		window_decoration_hover(server, NULL, CAPTION_TARGET_NONE);
	}
}

static const char *window_decoration_cursor(enum caption_target target) {
	switch (target) {
	case CAPTION_TARGET_RESIZE_NW: return "nw-resize";
	case CAPTION_TARGET_RESIZE_N: return "n-resize";
	case CAPTION_TARGET_RESIZE_NE: return "ne-resize";
	default: return "default";
	}
}

#endif
