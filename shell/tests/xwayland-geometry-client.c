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
static Window window;
static GC gc;
static unsigned long background, accent;
static FILE *journal;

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

static void event(XEvent *incoming) {
	if (incoming->type == ConfigureNotify) {
		XConfigureEvent *state = &incoming->xconfigure;
		width = state->width;
		height = state->height;
		fprintf(journal, "{\"event\":\"configure\",\"read_ms\":%.3f,\"x\":%d,\"y\":%d,\"width\":%d,\"height\":%d,\"synthetic\":%s}\n",
			milliseconds(), state->x, state->y, width, height, state->send_event ? "true" : "false");
		if (!frozen) paint();
	} else if (incoming->type == Expose && incoming->xexpose.count == 0 && !frozen) {
		paint();
	} else if (incoming->type == ButtonPress) {
		XButtonEvent *button = &incoming->xbutton;
		bool marker = button->x >= painted_width * 68 / 100 && button->x < painted_width * 82 / 100 &&
			button->y >= painted_height * 36 / 100 && button->y < painted_height * 53 / 100;
		fprintf(journal, "{\"event\":\"press\",\"read_ms\":%.3f,\"button\":%u,\"x\":%d,\"y\":%d,\"root_x\":%d,\"root_y\":%d,\"marker\":%s}\n",
			milliseconds(), button->button, button->x, button->y, button->x_root, button->y_root, marker ? "true" : "false");
	}
}

int main(int argc, char **argv) {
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
	XSelectInput(display, window, ExposureMask | StructureNotifyMask | ButtonPressMask);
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
			else return 2;
			puts("ok");
		}
	}
	XFreeGC(display, gc);
	XDestroyWindow(display, window);
	XCloseDisplay(display);
	fclose(journal);
	return 0;
}
