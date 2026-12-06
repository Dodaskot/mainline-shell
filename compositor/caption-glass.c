/* SPDX-License-Identifier: MIT */
#ifdef MAINLINE_HAS_GLASS_BACKDROP
#include "caption-glass.h"

#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <wlr/render/egl.h>
#include <wlr/render/gles2.h>
#include <wlr/util/log.h>

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#include "../ui/gpu/glass_gpu.h"
#pragma GCC diagnostic pop
#include "../ui/gpu/glass_themes.h"
#include "../ui/json_min.h"
#include "../ui/mainline_material_assets.h"
#include "../ui/icon_glass_geometry.h"

static Gg optics;
static const GLenum texture_units[] = {GL_TEXTURE1, GL_TEXTURE2, GL_TEXTURE5};

struct caption_gl_state {
	GLint draw, read, viewport[4], program, active, vao, vbo, row_length;
	GLint textures[3], samplers[3];
	GLboolean blending, scissors;
};

static void caption_gl_save(struct caption_gl_state *state) {
	glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &state->draw);
	glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &state->read);
	glGetIntegerv(GL_VIEWPORT, state->viewport);
	glGetIntegerv(GL_CURRENT_PROGRAM, &state->program);
	glGetIntegerv(GL_ACTIVE_TEXTURE, &state->active);
	glGetIntegerv(GL_VERTEX_ARRAY_BINDING, &state->vao);
	glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &state->vbo);
	glGetIntegerv(GL_UNPACK_ROW_LENGTH, &state->row_length);
	state->blending = glIsEnabled(GL_BLEND);
	state->scissors = glIsEnabled(GL_SCISSOR_TEST);
	for (size_t i = 0; i < sizeof(texture_units) / sizeof(*texture_units); i++) {
		glActiveTexture(texture_units[i]);
		glGetIntegerv(GL_TEXTURE_BINDING_2D, &state->textures[i]);
		glGetIntegerv(GL_SAMPLER_BINDING, &state->samplers[i]);
		glBindSampler(texture_units[i] - GL_TEXTURE0, 0);
	}
	glDisable(GL_BLEND);
	glDisable(GL_SCISSOR_TEST);
	glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
}

static void caption_gl_restore(const struct caption_gl_state *state) {
	glBindFramebuffer(GL_DRAW_FRAMEBUFFER, state->draw);
	glBindFramebuffer(GL_READ_FRAMEBUFFER, state->read);
	glViewport(state->viewport[0], state->viewport[1], state->viewport[2], state->viewport[3]);
	glUseProgram(state->program);
	glBindVertexArray(state->vao);
	glBindBuffer(GL_ARRAY_BUFFER, state->vbo);
	glPixelStorei(GL_UNPACK_ROW_LENGTH, state->row_length);
	for (size_t i = 0; i < sizeof(texture_units) / sizeof(*texture_units); i++) {
		glActiveTexture(texture_units[i]);
		glBindTexture(GL_TEXTURE_2D, state->textures[i]);
		glBindSampler(texture_units[i] - GL_TEXTURE0, state->samplers[i]);
	}
	glActiveTexture(state->active);
	if (state->blending) glEnable(GL_BLEND);
	if (state->scissors) glEnable(GL_SCISSOR_TEST);
}

struct caption_egl_state {
	EGLDisplay display;
	EGLContext context;
	EGLSurface draw, read;
};

static bool caption_egl_enter(struct wlr_renderer *renderer, struct caption_egl_state *old) {
	struct wlr_egl *egl = wlr_gles2_renderer_get_egl(renderer);
	*old = (struct caption_egl_state){eglGetCurrentDisplay(), eglGetCurrentContext(),
		eglGetCurrentSurface(EGL_DRAW), eglGetCurrentSurface(EGL_READ)};
	return eglMakeCurrent(wlr_egl_get_display(egl), EGL_NO_SURFACE, EGL_NO_SURFACE,
		wlr_egl_get_context(egl)) == EGL_TRUE;
}

static void caption_egl_leave(struct wlr_renderer *renderer, const struct caption_egl_state *old) {
	struct wlr_egl *egl = wlr_gles2_renderer_get_egl(renderer);
	EGLDisplay display = old->display == EGL_NO_DISPLAY ? wlr_egl_get_display(egl) : old->display;
	eglMakeCurrent(display, old->draw, old->read, old->context);
}

static void caption_gl_reset(void) {
	glDeleteProgram(optics.mask.program);
	glDeleteFramebuffers(1, &optics.mask.fbo);
	glDeleteTextures(1, &optics.mask.scene);
	glDeleteTextures(1, &optics.room_panels);
	if (optics.mask.vao) glDeleteVertexArrays(1, &optics.mask.vao);
	glDeleteBuffers(1, &optics.mask.buffer);
	for (size_t i = 0; i < GG_MASK_TEXTURES; i++) {
		glDeleteTextures(1, &optics.mask.fields[i].texture);
	}
	if (optics.gl_lib) dlclose(optics.gl_lib);
	if (optics.egl_lib) dlclose(optics.egl_lib);
	memset(&optics, 0, sizeof(optics));
}

bool caption_glass_start(struct wlr_renderer *renderer) {
	static const char *names[] = {"gtk-caption-minimize", "gtk-caption-maximize",
		"gtk-caption-restore", "gtk-caption-close"};
	for (size_t i = 0; i < sizeof(names) / sizeof(*names); i++) {
		if (!ml_icon_geometry(names[i], 22)) return false;
	}
	struct caption_egl_state old;
	if (!caption_egl_enter(renderer, &old)) return false;
	const char *version = (const char *)glGetString(GL_VERSION);
	int major = 0;
	if (version) sscanf(version, "OpenGL ES %d", &major);
	bool ready = false;
	if (major >= 3 && gg_load(&optics)) {
		struct caption_gl_state state;
		caption_gl_save(&state);
		optics.flip = -1.f;
		optics.optical = 1.f;
		ready = gg_mask_setup(&optics);
		if (ready) {
			glActiveTexture(GL_TEXTURE5);
			optics.room_panels = gg_room_panels();
			ready = optics.room_panels && glGetError() == GL_NO_ERROR;
		}
		caption_gl_restore(&state);
	}
	if (!ready) caption_gl_reset();
	caption_egl_leave(renderer, &old);
	return ready;
}

void caption_glass_stop(struct wlr_renderer *renderer) {
	struct caption_egl_state old;
	if (!optics.egl_lib || !caption_egl_enter(renderer, &old)) return;
	caption_gl_reset();
	caption_egl_leave(renderer, &old);
}

bool caption_glass_draw(int width, int height, const GgIcon *icons, size_t count,
		const struct caption_glass_light *light, bool bright, float opacity, const float basis[4]) {
	if (!optics.mask.program || width <= 0 || height <= 0 || !count || count > 3) return false;
	const MlIconGeometry *geometry[3];
	for (size_t i = 0; i < count; i++) {
		geometry[i] = ml_icon_geometry(icons[i].name, icons[i].size);
		if (!geometry[i]) return false;
	}
	struct caption_gl_state state;
	caption_gl_save(&state);
	bool complete = state.draw != 0;
	if (complete) {
		optics.w = width;
		optics.h = height;
		optics.back_fbo = state.draw;
		gg_surface_policy(&optics, light->flags);
		glActiveTexture(GL_TEXTURE5);
		glBindTexture(GL_TEXTURE_2D, optics.room_panels);
		GgLook look = gg_theme_material(light->theme, bright, false)->look;
		look.dispersion = .15f;
		float azimuth = light->azimuth * .01745329252f;
		float sx = sinf(azimuth), sy = -cosf(azimuth);
		float heading = atan2f(basis[0] * sx + basis[1] * sy, -basis[2] * sx - basis[3] * sy);
		gg_set_material_light(&optics, &look, heading * 57.2957795f, light->elevation, light->power);
		glUniform4fv(optics.mask.basis, 1, basis);
		for (size_t i = 0; complete && i < count; i++) {
			for (int j = 0; complete && j < geometry[i]->count; j++) {
				const MlIconLayer *layer = &geometry[i]->layers[j];
				GgPane pane = ml_icon_geometry_pane(&icons[i], layer);
				pane.kind *= opacity;
				complete = gg_mask_draw(&optics, &layer->mask, pane, false);
			}
		}
		complete = complete && glGetError() == GL_NO_ERROR;
	}
	caption_gl_restore(&state);
	return complete;
}
#endif
