/* SPDX-License-Identifier: MIT */
#define _POSIX_C_SOURCE 200809L
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <poll.h>
#include <time.h>
#include <unistd.h>
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>

static int width = 320, height = 210, painted_width, painted_height;
static bool frozen;
static Display *display;
static Window window, popup, submenu;
static GC gc;
static unsigned long background, accent, popup_background, popup_accent, submenu_background;
static FILE *journal;
static bool popup_follows_parent;
enum { POPUP_X = 64, POPUP_Y = 40, POPUP_WIDTH = 120, POPUP_HEIGHT = 72 };
enum { REANCHOR_X = 81, REANCHOR_Y = 50 };

static double milliseconds(void) {
	struct timespec now;
	clock_gettime(CLOCK_MONOTONIC, &now);
	return (double)now.tv_sec * 1000 + now.tv_nsec / 1000000.0;
}

static unsigned long colour(Colormap map, unsigned long rgb) {
	XColor value = {
		.red = (uint16_t)(((rgb >> 16) & 255) * 257),
		.green = (uint16_t)(((rgb >> 8) & 255) * 257),
		.blue = (uint16_t)((rgb & 255) * 257),
		.flags = DoRed | DoGreen | DoBlue,
	};
	if (!XAllocColor(display, map, &value)) exit(2);
	return value.pixel;
}

static void paint(void) {
	XSetForeground(display, gc, background);
	XFillRectangle(display, window, gc, 0, 0, (unsigned)width, (unsigned)height);
	int left = width * 68 / 100, top = height * 36 / 100;
	int right = width * 82 / 100, bottom = height * 53 / 100;
	XSetForeground(display, gc, accent);
	XFillRectangle(display, window, gc, left, top, (unsigned)(right - left), (unsigned)(bottom - top));
	XSync(display, False);
	painted_width = width;
	painted_height = height;
	fprintf(journal, "{\"event\":\"paint\",\"read_ms\":%.3f,\"width\":%d,\"height\":%d}\n", milliseconds(), width, height);
}

static void paint_popup(void) {
	XSetForeground(display, gc, popup_background);
	XFillRectangle(display, popup, gc, 0, 0, POPUP_WIDTH, POPUP_HEIGHT);
	XSetForeground(display, gc, popup_accent);
	XFillRectangle(display, popup, gc, 24, 16, 48, 36);
}

static void parent_origin(int *x, int *y) {
	Window child;
	XTranslateCoordinates(display, window, DefaultRootWindow(display), 0, 0, x, y, &child);
}

static Window create_menu(Window parent, int x, int y, unsigned width, unsigned height, unsigned long background) {
	XSetWindowAttributes attributes = {.override_redirect = True, .background_pixel = background,
		.event_mask = ExposureMask | StructureNotifyMask | ButtonPressMask};
	Window menu_window = XCreateWindow(display, DefaultRootWindow(display), x, y, width, height,
		0, CopyFromParent, InputOutput, CopyFromParent, CWOverrideRedirect | CWBackPixel | CWEventMask, &attributes);
	if (parent != None) XSetTransientForHint(display, menu_window, parent);
	Atom menu = XInternAtom(display, "_NET_WM_WINDOW_TYPE_POPUP_MENU", False);
	XChangeProperty(display, menu_window, XInternAtom(display, "_NET_WM_WINDOW_TYPE", False), XA_ATOM, 32,
		PropModeReplace, (const unsigned char *)&menu, 1);
	XMapRaised(display, menu_window);
	return menu_window;
}

static void show_popup(bool follow) {
	int x, y;
	parent_origin(&x, &y);
	x += POPUP_X;
	y += POPUP_Y;
	popup = create_menu(window, x, y, POPUP_WIDTH, POPUP_HEIGHT, popup_background);
	popup_follows_parent = follow;
	paint_popup();
	int status = XGrabPointer(display, popup, True, ButtonPressMask | ButtonReleaseMask | PointerMotionMask,
		GrabModeAsync, GrabModeAsync, None, None, CurrentTime);
	XSync(display, False);
	fprintf(journal, "{\"event\":\"popup-open\",\"read_ms\":%.3f,\"x\":%d,\"y\":%d,\"grab\":%d}\n",
		milliseconds(), x, y, status);
}

static void show_submenu(const XButtonEvent *button) {
	int x = button->x_root + POPUP_WIDTH - button->x + 4;
	int y = button->y_root - button->y + 6;
	submenu = create_menu(popup, x, y, 92, 48, submenu_background);
	XSync(display, False);
	fprintf(journal, "{\"event\":\"submenu-open\",\"read_ms\":%.3f,\"x\":%d,\"y\":%d}\n", milliseconds(), x, y);
}

static void close_popup(void) {
	XUngrabPointer(display, CurrentTime);
	if (submenu) {
		XDestroyWindow(display, submenu);
		submenu = None;
	}
	XDestroyWindow(display, popup);
	popup = None;
	XSync(display, False);
	fprintf(journal, "{\"event\":\"popup-closed\",\"read_ms\":%.3f}\n", milliseconds());
}

static void event(XEvent *incoming) {
	if (incoming->type == ConfigureNotify) {
		XConfigureEvent *state = &incoming->xconfigure;
		if (state->window == submenu) return;
		if (state->window == popup) {
			fprintf(journal, "{\"event\":\"popup-configure\",\"read_ms\":%.3f,\"x\":%d,\"y\":%d}\n",
				milliseconds(), state->x, state->y);
			return;
		}
		width = state->width;
		height = state->height;
		fprintf(journal, "{\"event\":\"configure\",\"read_ms\":%.3f,\"x\":%d,\"y\":%d,\"width\":%d,\"height\":%d,\"synthetic\":%s}\n",
			milliseconds(), state->x, state->y, width, height, state->send_event ? "true" : "false");
		if (!frozen) paint();
		if (popup && popup_follows_parent) {
			int x, y;
			parent_origin(&x, &y);
			XMoveWindow(display, popup, x + REANCHOR_X, y + REANCHOR_Y);
			XFlush(display);
		}
	} else if (incoming->type == Expose && incoming->xexpose.count == 0) {
		if (incoming->xexpose.window == popup) paint_popup();
		else if (!frozen && incoming->xexpose.window == window) paint();
	} else if (incoming->type == ButtonPress) {
		XButtonEvent *button = &incoming->xbutton;
		bool in_popup = button->window == popup;
		bool in_submenu = button->window == submenu;
		bool marker = in_popup ? button->x >= 24 && button->x < 72 && button->y >= 16 && button->y < 52 :
			button->x >= painted_width * 68 / 100 && button->x < painted_width * 82 / 100 &&
			button->y >= painted_height * 36 / 100 && button->y < painted_height * 53 / 100;
		fprintf(journal, "{\"event\":\"press\",\"read_ms\":%.3f,\"button\":%u,\"x\":%d,\"y\":%d,\"root_x\":%d,\"root_y\":%d,\"marker\":%s,\"target\":\"%s\"}\n",
			milliseconds(), button->button, button->x, button->y, button->x_root, button->y_root,
			marker ? "true" : "false", in_popup ? "popup" : in_submenu ? "submenu" : "parent");
		if (in_popup && marker && button->button == Button3 && !submenu) show_submenu(button);
	} else if (incoming->type == KeyPress) {
		fprintf(journal, "{\"event\":\"key\",\"read_ms\":%.3f,\"keycode\":%u,\"target\":\"%s\"}\n",
			milliseconds(), incoming->xkey.keycode, incoming->xkey.window == popup ? "popup" : "parent");
	}
}

static int parentless_popup(int x, int y) {
	display = XOpenDisplay(NULL);
	if (!display) return 2;
	int screen = DefaultScreen(display);
	Window menu = create_menu(None, x, y, 480, 390, colour(DefaultColormap(display, screen), 0xf25f8e));
	XStoreName(display, menu, "Dock parentless override QA");
	XWindowAttributes attributes;
	Window transient;
	if (!XGetWindowAttributes(display, menu, &attributes) || !attributes.override_redirect ||
			attributes.map_state != IsViewable || XGetTransientForHint(display, menu, &transient)) return 2;
	printf("{\"x\":%d,\"y\":%d,\"width\":%d,\"height\":%d,\"override_redirect\":true,\"transient\":false}\n",
		attributes.x, attributes.y, attributes.width, attributes.height);
	fflush(stdout);
	(void)getchar();
	XDestroyWindow(display, menu);
	XCloseDisplay(display);
	return 0;
}

int main(int argc, char **argv) {
	if (argc == 4 && !strcmp(argv[1], "--parentless-popup")) {
		return parentless_popup(atoi(argv[2]), atoi(argv[3]));
	}
	if (argc != 2 || !(journal = fopen(argv[1], "w"))) return 2;
	setvbuf(journal, NULL, _IOLBF, 0);
	setvbuf(stdout, NULL, _IOLBF, 0);
	setvbuf(stdin, NULL, _IONBF, 0);
	display = XOpenDisplay(NULL);
	if (!display) return 2;
	int screen = DefaultScreen(display);
	Colormap map = DefaultColormap(display, screen);
	background = colour(map, 0xe6def0);
	accent = colour(map, 0x34eda4);
	popup_background = colour(map, 0xf0af42);
	popup_accent = colour(map, 0xd8405e);
	submenu_background = colour(map, 0xc07afa);
	window = XCreateSimpleWindow(display, RootWindow(display, screen), 20, 20, (unsigned)width, (unsigned)height,
		0, BlackPixel(display, screen), BlackPixel(display, screen));
	XSetWindowAttributes attributes = {.bit_gravity = NorthWestGravity};
	XChangeWindowAttributes(display, window, CWBitGravity, &attributes);
	XStoreName(display, window, "Mainline external X11 geometry fixture");
	XClassHint hints = {.res_name = "mainline-x11-probe", .res_class = "MainlineX11Probe"};
	XSetClassHint(display, window, &hints);
	unsigned long pid = (unsigned long)getpid();
	XChangeProperty(display, window, XInternAtom(display, "_NET_WM_PID", False), XA_CARDINAL, 32,
		PropModeReplace, (const unsigned char *)&pid, 1);
	XSelectInput(display, window, ExposureMask | StructureNotifyMask | ButtonPressMask | KeyPressMask);
	gc = XCreateGC(display, window, 0, NULL);
	XMapWindow(display, window);
	XFlush(display);
	puts("ready");
	struct pollfd requests[] = {{.fd = STDIN_FILENO, .events = POLLIN}, {.fd = ConnectionNumber(display), .events = POLLIN}};
	for (;;) {
		while (XPending(display)) {
			XEvent next;
			XNextEvent(display, &next);
			event(&next);
		}
		if (poll(requests, 2, -1) < 0 || requests[0].revents & (POLLERR | POLLHUP)) break;
		if (requests[0].revents & POLLIN) {
			char command[64];
			if (!fgets(command, sizeof(command), stdin)) break;
			if (!strcmp(command, "freeze\n")) frozen = true;
			else if (!strcmp(command, "paint\n")) paint();
			else if (!strcmp(command, "popup grab\n") && !popup) show_popup(false);
			else if (!strcmp(command, "popup follow\n") && !popup) show_popup(true);
			else if (!strcmp(command, "popup close\n") && popup) close_popup();
			else return 2;
			puts("ok");
		}
	}
	if (popup) close_popup();
	XFreeGC(display, gc);
	XDestroyWindow(display, window);
	XCloseDisplay(display);
	fclose(journal);
	return 0;
}
