/* SPDX-License-Identifier: MIT */
#ifndef A22X_GLASS_GPU_MASK_DRAW_H
#define A22X_GLASS_GPU_MASK_DRAW_H

/* The mask variant gets the same material and light uniforms as the other
   GG programs. Its input is the composition beneath the layer, including
   any glass, ink or earlier pigment already drawn there. */
static inline bool gg_mask_setup(Gg *g)
{
    if (g->mask.attempted) return g->mask.program != 0;
    g->mask.attempted = true;
    g->variant = GG_BUTTON_V | GG_MASKED;
    GgGLuint program = gg_program(g, GG_VS, GG_GLASS_FS);
    g->variant = GG_PLAIN;
    if (!program) return false;
    gg_configure_material(g, 8, program);
    gg_glUniform1i(gg_glGetUniformLocation(program, "maskField"), 2);
    gg_glUniform1i(gg_glGetUniformLocation(program, "maskScene"), 1);
    g->mask.scene_box = gg_glGetUniformLocation(program, "maskSceneBox");
    g->mask.basis = gg_glGetUniformLocation(program, "maskBasis");
    g->mask.stroke_contrast = gg_glGetUniformLocation(program, "maskStrokeContrast");
    gg_glUniform4f(g->mask.basis, 1, 0, 0, 1);
    gg_glActiveTexture(GG_GL_TEXTURE0 + 1);
    g->mask.scene = gg_texture(GG_MASK_SCENE_SIZE, GG_MASK_SCENE_SIZE, NULL, GG_GL_LINEAR);
    gg_glGenFramebuffers(1, &g->mask.fbo);
    gg_glBindFramebuffer(GG_GL_FRAMEBUFFER, g->mask.fbo);
    gg_glFramebufferTexture2D(GG_GL_FRAMEBUFFER, GG_GL_COLOR_ATTACHMENT0,
                             GG_GL_TEXTURE_2D, g->mask.scene, 0);
    if (gg_glCheckFramebufferStatus(GG_GL_FRAMEBUFFER) != GG_GL_FRAMEBUFFER_COMPLETE)
        return false;
    gg_glGenVertexArrays(1, &g->mask.vao);
    gg_glBindVertexArray(g->mask.vao);
    gg_glGenBuffers(1, &g->mask.buffer);
    gg_glBindBuffer(GG_GL_ARRAY_BUFFER, g->mask.buffer);
    for (GgGLuint k = 0; k < GG_ATTRS; k++) {
        gg_glEnableVertexAttribArray(k);
        gg_glVertexAttribPointer(k, 4, GG_GL_FLOAT, 0, sizeof(GgPane),
                                (const void *)(uintptr_t)gg_attr_offset[k]);
        gg_glVertexAttribDivisor(k, 1);
    }
    if (gg_glGetError()) return false;
    g->mask.program = program;
    return true;
}

static bool gg_mask_bind(Gg *g, const GgMask *mask)
{
    unsigned slot = 0;
    for (unsigned i = 0; i < GG_MASK_TEXTURES; i++) {
        if (g->mask.fields[i].serial == mask->serial) {
            g->mask.fields[i].used = ++g->mask.clock;
            gg_glBindTexture(GG_GL_TEXTURE_2D, g->mask.fields[i].texture);
            return true;
        }
        if (g->mask.fields[i].used < g->mask.fields[slot].used) slot = i;
    }
    if (!g->mask.fields[slot].texture)
        gg_glGenTextures(1, &g->mask.fields[slot].texture);
    gg_glBindTexture(GG_GL_TEXTURE_2D, g->mask.fields[slot].texture);
    int size = mask->size + 2 * GG_MASK_GUTTER;
    gg_glPixelStorei(GG_GL_UNPACK_ROW_LENGTH, 0);
    gg_glTexImage2D(GG_GL_TEXTURE_2D, 0, GG_GL_RG16F, size, size, 0,
                   GG_GL_RG, GG_GL_HALF_FLOAT, mask->pixels);
    gg_glTexParameteri(GG_GL_TEXTURE_2D, GG_GL_TEXTURE_MIN_FILTER, GG_GL_LINEAR);
    gg_glTexParameteri(GG_GL_TEXTURE_2D, GG_GL_TEXTURE_MAG_FILTER, GG_GL_LINEAR);
    gg_glTexParameteri(GG_GL_TEXTURE_2D, GG_GL_TEXTURE_WRAP_S, GG_GL_CLAMP_TO_EDGE);
    gg_glTexParameteri(GG_GL_TEXTURE_2D, GG_GL_TEXTURE_WRAP_T, GG_GL_CLAMP_TO_EDGE);
    if (gg_glGetError()) {
        g->mask.fields[slot].serial = 0;
        return false;
    }
    g->mask.fields[slot].serial = mask->serial;
    g->mask.fields[slot].used = ++g->mask.clock;
    return true;
}

/* A native-pixel layer. Its caller supplies height and lift from the
   current input state and invokes gg_draw first to put the scene behind it. */
static inline bool gg_mask_draw(Gg *g, const GgMask *mask, GgPane pane, bool stroke_contrast)
{
    if (!g->mask.program || !mask->serial || !mask->pixels ||
        mask->size < 1 || mask->size > GG_MASK_MAX) return false;
    int x0 = (int)fmaxf(0, pane.box[0] - GG_MASK_MARGIN);
    int y0 = (int)fmaxf(0, pane.box[1] - GG_MASK_MARGIN);
    int x1 = (int)fminf(g->out_cols ? g->out_cols : g->w, pane.box[2] + GG_MASK_MARGIN);
    int y1 = (int)fminf(g->out_rows ? g->out_rows : g->h, pane.box[3] + GG_MASK_MARGIN);
    if (x1 <= x0 || y1 <= y0) return true;
    pane.radius = copysignf(GG_MASK_MARGIN,pane.radius);
    pane.clip[0] = fmaxf(pane.clip[0], x0);
    pane.clip[1] = fmaxf(pane.clip[1], y0);
    pane.clip[2] = fminf(pane.clip[2], x1);
    pane.clip[3] = fminf(pane.clip[3], y1);
    if (pane.clip[2] <= pane.clip[0] || pane.clip[3] <= pane.clip[1]) return true;
    gg_scale_pane(&pane, g->optical);
    GgGLuint target = g->shared ? g->out_fbo[g->out] : g->back_fbo;
    gg_glActiveTexture(GG_GL_TEXTURE0 + 2);
    if (!gg_mask_bind(g, mask)) return false;
    int sy0 = g->flip > 0.f ? g->h - y0 : y0;
    int sy1 = g->flip > 0.f ? g->h - y1 : y1;
    gg_glBindFramebuffer(GG_GL_READ_FRAMEBUFFER, target);
    gg_glBindFramebuffer(GG_GL_DRAW_FRAMEBUFFER, g->mask.fbo);
    gg_glBlitFramebuffer(x0, sy0, x1, sy1, 0, 0, x1 - x0, y1 - y0,
                        GG_GL_COLOR_BUFFER_BIT, GG_GL_NEAREST);
    gg_glBindFramebuffer(GG_GL_FRAMEBUFFER, target);
    gg_glViewport(0, 0, g->w, g->h);
    gg_glActiveTexture(GG_GL_TEXTURE0 + 1);
    gg_glBindTexture(GG_GL_TEXTURE_2D, g->mask.scene);
    gg_glBindVertexArray(g->mask.vao);
    gg_glBindBuffer(GG_GL_ARRAY_BUFFER, g->mask.buffer);
    gg_glBufferData(GG_GL_ARRAY_BUFFER, sizeof(pane), &pane, GG_GL_DYNAMIC_DRAW);
    gg_glUseProgram(g->mask.program);
    gg_glUniform4f(g->mask.scene_box, x0, y0, x1 - x0, y1 - y0);
    gg_glUniform1i(g->mask.stroke_contrast, stroke_contrast);
    gg_glDrawArraysInstanced(GG_GL_TRIANGLES, 0, 6, 1);
    return gg_glGetError() == 0;
}
#endif
