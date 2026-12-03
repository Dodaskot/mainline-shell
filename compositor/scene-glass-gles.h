/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_SCENE_GLASS_GLES_H
#define MAINLINE_SCENE_GLASS_GLES_H

#include <GLES2/gl2.h>
#include <GLES2/gl2ext.h>
#include <wlr/render/egl.h>
#include <wlr/render/gles2.h>

/* The wlroots GLES2 scene pass draws immediately. sample callbacks may
 * compose into its currently bound FBO, which has a buffer-local origin
 * matching gl_FragCoord. Scratch textures stay in the renderer's EGL context. */
struct glass_gles {
	GLuint program, framebuffer, vertex_array, vertices, source, horizontal;
	GLint pixel, extent, origin, source_size, step, mask, radius, opacity, bevel;
	int source_width, source_height, horizontal_width, horizontal_height;
	PFNGLBINDVERTEXARRAYOESPROC bind_vertex_array;
	bool unavailable, reported;
};

static GLuint glass_compile_shader(GLenum type, const char *source) {
	GLuint shader = glCreateShader(type);
	glShaderSource(shader, 1, &source, NULL);
	glCompileShader(shader);
	GLint compiled = GL_FALSE;
	glGetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
	if (!compiled) {
		char message[384];
		glGetShaderInfoLog(shader, sizeof(message), NULL, message);
		wlr_log(WLR_INFO, "Glass backdrop shader: %s", message);
		glDeleteShader(shader);
		return 0;
	}
	return shader;
}

static bool glass_gles_init(struct glass_gles *glass) {
	if (glass->unavailable || glass->program) {
		return !glass->unavailable;
	}
	static const char vertex[] =
		"attribute vec2 position;\n"
		"void main() { gl_Position = vec4(position, 0.0, 1.0); }\n";
	static const char fragment[] =
		"precision highp float;\n"
		"uniform sampler2D image;\n"
		"uniform vec2 pixel, extent, origin, source_size, step;\n"
		"uniform vec4 mask;\n"
		"uniform float radius, opacity, bevel;\n"
		"vec4 fetch(vec2 p) {\n"
		"  return texture2D(image, clamp(p, vec2(0.5), extent - 0.5) * pixel);\n"
		"}\n"
		"void main() {\n"
		"  vec2 p = (gl_FragCoord.xy - origin) * source_size;\n"
		"  vec2 local = gl_FragCoord.xy - mask.xy;\n"
		"  vec2 q = abs(local) - mask.zw + radius;\n"
		"  vec2 corner = max(q, vec2(0.0));\n"
		"  float d = length(corner) + min(max(q.x, q.y), 0.0) - radius;\n"
		"  if (d < 0.0 && d > -bevel) {\n"
		"    vec2 side = q.x > q.y ? vec2(1.0, 0.0) : vec2(0.0, 1.0);\n"
		"    vec2 normal = sign(local) * (max(q.x, q.y) > 0.0 ? normalize(corner) : side);\n"
		"    float edge = smoothstep(0.0, bevel * 0.25, -d) * (1.0 - smoothstep(bevel * 0.25, bevel, -d));\n"
		"    p -= normal * edge * (bevel * 0.29) * source_size;\n"
		"  }\n"
		"  vec4 spread = fetch(p) * 0.227027;\n"
		"  spread += (fetch(p + step * 1.384615) + fetch(p - step * 1.384615)) * 0.316216;\n"
		"  spread += (fetch(p + step * 3.230769) + fetch(p - step * 3.230769)) * 0.070270;\n"
		"  float coverage = opacity * (1.0 - smoothstep(-1.0, 0.2, d));\n"
		"  gl_FragColor = spread * coverage;\n"
		"}\n";
	PFNGLGENVERTEXARRAYSOESPROC gen_vertex_arrays =
		(PFNGLGENVERTEXARRAYSOESPROC)eglGetProcAddress("glGenVertexArraysOES");
	glass->bind_vertex_array =
		(PFNGLBINDVERTEXARRAYOESPROC)eglGetProcAddress("glBindVertexArrayOES");
	if (!gen_vertex_arrays || !glass->bind_vertex_array) {
		glass->unavailable = true;
		return false;
	}
	GLuint vertex_shader = glass_compile_shader(GL_VERTEX_SHADER, vertex);
	GLuint fragment_shader = glass_compile_shader(GL_FRAGMENT_SHADER, fragment);
	if (vertex_shader && fragment_shader) {
		glass->program = glCreateProgram();
		glAttachShader(glass->program, vertex_shader);
		glAttachShader(glass->program, fragment_shader);
		glBindAttribLocation(glass->program, 0, "position");
		glLinkProgram(glass->program);
	}
	glDeleteShader(vertex_shader);
	glDeleteShader(fragment_shader);
	GLint linked = GL_FALSE;
	if (glass->program) {
		glGetProgramiv(glass->program, GL_LINK_STATUS, &linked);
	}
	if (!linked) {
		glDeleteProgram(glass->program);
		glass->program = 0;
		glass->unavailable = true;
		return false;
	}
	glass->pixel = glGetUniformLocation(glass->program, "pixel");
	glass->extent = glGetUniformLocation(glass->program, "extent");
	glass->origin = glGetUniformLocation(glass->program, "origin");
	glass->source_size = glGetUniformLocation(glass->program, "source_size");
	glass->step = glGetUniformLocation(glass->program, "step");
	glass->mask = glGetUniformLocation(glass->program, "mask");
	glass->radius = glGetUniformLocation(glass->program, "radius");
	glass->opacity = glGetUniformLocation(glass->program, "opacity");
	glass->bevel = glGetUniformLocation(glass->program, "bevel");
	/* Samplers initially point at texture unit zero. */
	GLint old_vertex_array, old_buffer;
	glGetIntegerv(GL_VERTEX_ARRAY_BINDING_OES, &old_vertex_array);
	glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &old_buffer);
	gen_vertex_arrays(1, &glass->vertex_array);
	glass->bind_vertex_array(glass->vertex_array);
	glGenBuffers(1, &glass->vertices);
	glBindBuffer(GL_ARRAY_BUFFER, glass->vertices);
	static const GLfloat quad[] = {-1, -1, 1, -1, -1, 1, 1, 1};
	glBufferData(GL_ARRAY_BUFFER, sizeof(quad), quad, GL_STATIC_DRAW);
	glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, NULL);
	glEnableVertexAttribArray(0);
	glass->bind_vertex_array(old_vertex_array);
	glBindBuffer(GL_ARRAY_BUFFER, old_buffer);
	glGenFramebuffers(1, &glass->framebuffer);
	glGenTextures(1, &glass->source);
	glGenTextures(1, &glass->horizontal);
	glass->unavailable = !glass->framebuffer || !glass->source ||
		!glass->horizontal || !glass->vertex_array || !glass->vertices;
	return !glass->unavailable;
}

static bool glass_allocate_texture(GLuint texture, int *width, int *height, int w, int h) {
	glBindTexture(GL_TEXTURE_2D, texture);
	if (w > *width || h > *height) {
		/* Round to spare reallocations while a window is actively resized. */
		w = (w + 63) & ~63;
		h = (h + 63) & ~63;
		int cached_width = w > *width ? w : *width;
		int cached_height = h > *height ? h : *height;
		if ((int64_t)cached_width * cached_height <= 3840 * 2176) {
			w = cached_width;
			h = cached_height;
		}
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
		if (glGetError() != GL_NO_ERROR) {
			return false;
		}
		*width = w;
		*height = h;
	}
	return true;
}

static bool glass_gles_draw(struct glass_gles *glass, struct wlr_renderer *renderer,
		const struct wlr_box *frame, const struct wlr_box *visible, const struct wlr_box *region,
		float radius, float blur, float bevel, float opacity) {
	struct wlr_egl *egl = wlr_gles2_renderer_get_egl(renderer);
	if (eglGetCurrentContext() != wlr_egl_get_context(egl) || !glass_gles_init(glass)) {
		return false;
	}
	GLint output, old_texture, old_active_texture, old_program, old_vertex_array, viewport[4];
	glGetIntegerv(GL_FRAMEBUFFER_BINDING, &output);
	if (!output) {
		return false;
	}
	glGetIntegerv(GL_VIEWPORT, viewport);
	glGetIntegerv(GL_CURRENT_PROGRAM, &old_program);
	glGetIntegerv(GL_VERTEX_ARRAY_BINDING_OES, &old_vertex_array);
	glGetIntegerv(GL_ACTIVE_TEXTURE, &old_active_texture);
	GLboolean old_blend = glIsEnabled(GL_BLEND);
	glActiveTexture(GL_TEXTURE0);
	glGetIntegerv(GL_TEXTURE_BINDING_2D, &old_texture);
	bool drawn = false;
	if (!glass_allocate_texture(glass->source, &glass->source_width, &glass->source_height,
			region->width, region->height)) {
		goto restore;
	}
	glCopyTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, region->x, region->y, region->width, region->height);
	if (glGetError() != GL_NO_ERROR) {
		goto restore;
	}
	int small_width = (region->width + 1) / 2;
	int small_height = (region->height + 1) / 2;
	if (!glass_allocate_texture(glass->horizontal, &glass->horizontal_width,
			&glass->horizontal_height, small_width, small_height)) {
		goto restore;
	}
	glBindFramebuffer(GL_FRAMEBUFFER, glass->framebuffer);
	glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, glass->horizontal, 0);
	if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
		goto restore;
	}
	glViewport(0, 0, small_width, small_height);
	glDisable(GL_BLEND);
	glass->bind_vertex_array(glass->vertex_array);
	glUseProgram(glass->program);
	glBindTexture(GL_TEXTURE_2D, glass->source);
	glUniform2f(glass->pixel, 1.f / glass->source_width, 1.f / glass->source_height);
	glUniform2f(glass->extent, region->width, region->height);
	glUniform2f(glass->origin, 0, 0);
	glUniform2f(glass->source_size, (float)region->width / small_width,
		(float)region->height / small_height);
	glUniform2f(glass->step, blur, 0);
	glUniform4f(glass->mask, 0, 0, small_width + 1, small_height + 1);
	glUniform1f(glass->radius, 0);
	glUniform1f(glass->opacity, 1);
	glUniform1f(glass->bevel, 0);
	glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);

	glBindFramebuffer(GL_FRAMEBUFFER, output);
	glViewport(visible->x, visible->y, visible->width, visible->height);
	glEnable(GL_BLEND);
	glBindTexture(GL_TEXTURE_2D, glass->horizontal);
	glUniform2f(glass->pixel, 1.f / glass->horizontal_width, 1.f / glass->horizontal_height);
	glUniform2f(glass->extent, small_width, small_height);
	glUniform2f(glass->origin, region->x, region->y);
	glUniform2f(glass->source_size, (float)small_width / region->width,
		(float)small_height / region->height);
	glUniform2f(glass->step, 0, blur * small_height / region->height);
	glUniform4f(glass->mask, frame->x + frame->width * .5f, frame->y + frame->height * .5f,
		frame->width * .5f, frame->height * .5f);
	glUniform1f(glass->radius, radius);
	glUniform1f(glass->opacity, opacity);
	glUniform1f(glass->bevel, bevel);
	glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
	drawn = true;

restore:
	glBindFramebuffer(GL_FRAMEBUFFER, output);
	glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
	glass->bind_vertex_array(old_vertex_array);
	glUseProgram(old_program);
	glBindTexture(GL_TEXTURE_2D, old_texture);
	glActiveTexture(old_active_texture);
	if (!old_blend) {
		glDisable(GL_BLEND);
	} else {
		glEnable(GL_BLEND);
	}
	return drawn;
}

#endif
