/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_DESKTOP_WINDOW_RESIZE_H
#define MAINLINE_DESKTOP_WINDOW_RESIZE_H

#include <stdbool.h>
#include "xdg-shell-client-protocol.h"

enum { DESKTOP_RESIZE_EDGE_LP = 8, DESKTOP_RESIZE_CORNER_LP = 22 };

static bool desktop_resize_state_blocks(uint32_t state) {
    return state == XDG_TOPLEVEL_STATE_MAXIMIZED || state == XDG_TOPLEVEL_STATE_FULLSCREEN ||
           (state >= XDG_TOPLEVEL_STATE_TILED_LEFT && state <= XDG_TOPLEVEL_STATE_TILED_BOTTOM);
}

/* The corner grip extends along the two neighboring edges without covering
 * the interior, where titlebar controls and application input remain active. */
static enum xdg_toplevel_resize_edge desktop_resize_hit(double x, double y, int width, int height) {
    const int edge = DESKTOP_RESIZE_EDGE_LP, corner = DESKTOP_RESIZE_CORNER_LP;
    if (x < 0 || y < 0 || x >= width || y >= height || width < 2 * corner || height < 2 * corner)
        return XDG_TOPLEVEL_RESIZE_EDGE_NONE;

    bool at_left = x < edge, at_right = x >= width - edge;
    bool at_top = y < edge, at_bottom = y >= height - edge;
    int side = at_left ? XDG_TOPLEVEL_RESIZE_EDGE_LEFT : at_right ? XDG_TOPLEVEL_RESIZE_EDGE_RIGHT : 0;
    int vertical = at_top ? XDG_TOPLEVEL_RESIZE_EDGE_TOP : at_bottom ? XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM : 0;
    if (side && !vertical)
        vertical = y < corner ? XDG_TOPLEVEL_RESIZE_EDGE_TOP :
                   y >= height - corner ? XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM : 0;
    if (vertical && !side)
        side = x < corner ? XDG_TOPLEVEL_RESIZE_EDGE_LEFT :
               x >= width - corner ? XDG_TOPLEVEL_RESIZE_EDGE_RIGHT : 0;
    return side | vertical;
}

struct DesktopResizeCursor {
    const char *name;
    const char *fallback;
};

static struct DesktopResizeCursor desktop_resize_cursor(enum xdg_toplevel_resize_edge edge) {
    static const struct DesktopResizeCursor cursors[] = {
        [XDG_TOPLEVEL_RESIZE_EDGE_NONE] = {"default", "left_ptr"},
        [XDG_TOPLEVEL_RESIZE_EDGE_TOP] = {"n-resize", "top_side"},
        [XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM] = {"s-resize", "bottom_side"},
        [XDG_TOPLEVEL_RESIZE_EDGE_LEFT] = {"w-resize", "left_side"},
        [XDG_TOPLEVEL_RESIZE_EDGE_RIGHT] = {"e-resize", "right_side"},
        [XDG_TOPLEVEL_RESIZE_EDGE_TOP_LEFT] = {"nw-resize", "top_left_corner"},
        [XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM_LEFT] = {"sw-resize", "bottom_left_corner"},
        [XDG_TOPLEVEL_RESIZE_EDGE_TOP_RIGHT] = {"ne-resize", "top_right_corner"},
        [XDG_TOPLEVEL_RESIZE_EDGE_BOTTOM_RIGHT] = {"se-resize", "bottom_right_corner"},
    };
    return cursors[edge];
}

#endif
