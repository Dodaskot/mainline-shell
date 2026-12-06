# SPDX-License-Identifier: MIT
PKG_CONFIG ?= pkg-config
CC ?= cc
CFLAGS ?= -O2 -g
CPPFLAGS += -D_POSIX_C_SOURCE=200809L -DWLR_USE_UNSTABLE -I.protocols
WAYLAND_SCANNER ?= wayland-scanner
COMPOSITOR_PKGS = wlroots-0.20 wayland-server wayland-client xkbcommon json-c libdrm libinput pangocairo fontconfig libpng librsvg-2.0
WAYLAND_PROTOCOLS ?= $(shell $(PKG_CONFIG) --variable=pkgdatadir wayland-protocols)
IDLE_INHIBIT_XML = $(WAYLAND_PROTOCOLS)/unstable/idle-inhibit/idle-inhibit-unstable-v1.xml
COMPOSITOR_ACCESSIBILITY ?= $(shell $(PKG_CONFIG) --exists atk atk-bridge-2.0 && printf 1)
ifeq ($(COMPOSITOR_ACCESSIBILITY),1)
CPPFLAGS += -DMAINLINE_HAS_CAPTION_ACCESSIBILITY
COMPOSITOR_PKGS += atk atk-bridge-2.0
endif
ifeq ($(shell $(PKG_CONFIG) --variable=have_xwayland wlroots-0.20),true)
CPPFLAGS += -DMAINLINE_HAS_XWAYLAND
COMPOSITOR_PKGS += xau
endif
ifeq ($(shell $(PKG_CONFIG) --variable=have_gles2_renderer wlroots-0.20),true)
ifneq ($(shell $(PKG_CONFIG) --exists egl glesv2 pixman-1 && printf 1),)
CPPFLAGS += -DMAINLINE_HAS_GLASS_BACKDROP
COMPOSITOR_PKGS += egl glesv2 pixman-1
endif
endif
COMPOSITOR_CFLAGS = $(shell $(PKG_CONFIG) --cflags $(COMPOSITOR_PKGS))
COMPOSITOR_LIBS = $(shell $(PKG_CONFIG) --libs $(COMPOSITOR_PKGS))
COMPOSITOR_SOURCES = mainline.c caption-glass.c ../ui/json_min.c
COMPOSITOR_PROTOCOLS = .protocols/mainline-desktop-v1.c .protocols/mainline-window-light-v1.c \
	.protocols/mainline-overview-v1.c .protocols/wlr-foreign-toplevel-management-unstable-v1.c \
	.protocols/idle-inhibit-v1.c
.PHONY: all clean check-mobile-panel-scale
all: mainline-compositor mainline-desktop-control

.protocols/mobile-rotation-touch: CPPFLAGS += -DMAINLINE_TEST_ROTATION_TOUCH
.protocols/mobile-rotation-touch: rotation-touch-fixture.h
mainline-compositor .protocols/mobile-rotation-touch: $(COMPOSITOR_SOURCES) caption-glass.h caption-glass-scene.h desktop-protocol.h session-lock.h idle-parent-wayland.h bindings-config.h bindings-input.h \
		workspaces.h output-recovery.h screenshot.h window-transitions.h window-geometry-motion.h window-dock-motion.h window-light.h window-decoration.h window-client.h xwayland-desktop.h caption-accessibility.h scene-glass.h scene-glass-gles.h overview-preview.h mobile-rotation.h mobile-panel-scale.h $(COMPOSITOR_PROTOCOLS) \
		.protocols/mainline-desktop-v1.server.h .protocols/mainline-window-light-v1.server.h \
		.protocols/mainline-overview-v1.server.h .protocols/idle-inhibit-v1.client.h \
		.protocols/wlr-layer-shell-unstable-v1-protocol.h ../ui/theme_file_format.h ../ui/desktop_geometry.h ../ui/icon_glass_geometry.h \
		../ui/mainline_material_assets.h ../ui/icon_optical_motion.h $(wildcard ../ui/gpu/*.h)
	$(CC) $(CPPFLAGS) $(CFLAGS) -Wall -Wextra -Wno-unused-parameter $(COMPOSITOR_CFLAGS) $(COMPOSITOR_SOURCES) $(COMPOSITOR_PROTOCOLS) $(LDFLAGS) -o $@ $(COMPOSITOR_LIBS)

check-mobile-panel-scale: .protocols/test-mobile-panel-scale
	./.protocols/test-mobile-panel-scale

.protocols/test-mobile-panel-scale: test-mobile-panel-scale.c mobile-panel-scale.h
	mkdir -p .protocols
	$(CC) $(CFLAGS) -Wall -Wextra $(shell $(PKG_CONFIG) --cflags libdrm) $< $(LDFLAGS) -o $@

mainline-desktop-control: desktop-control.c .protocols/mainline-desktop-v1.client.h .protocols/mainline-desktop-v1.c
	$(CC) $(CPPFLAGS) $(CFLAGS) -Wall -Wextra -Wno-unused-parameter $(shell $(PKG_CONFIG) --cflags wayland-client json-c) desktop-control.c .protocols/mainline-desktop-v1.c $(LDFLAGS) -o $@ $(shell $(PKG_CONFIG) --libs wayland-client json-c)

.protocols/%.server.h: %.xml
	mkdir -p .protocols
	$(WAYLAND_SCANNER) server-header $< $@

.protocols/%.client.h: %.xml
	mkdir -p .protocols
	$(WAYLAND_SCANNER) client-header $< $@

.protocols/%.c: %.xml
	mkdir -p .protocols
	$(WAYLAND_SCANNER) private-code $< $@

.protocols/wlr-layer-shell-unstable-v1-protocol.h: ../ui/wayland-protocols/wlr-layer-shell-unstable-v1.xml
	mkdir -p .protocols
	$(WAYLAND_SCANNER) server-header $< $@

.protocols/wlr-foreign-toplevel-management-unstable-v1.c: ../ui/wayland-protocols/wlr-foreign-toplevel-management-unstable-v1.xml
	mkdir -p .protocols
	$(WAYLAND_SCANNER) private-code $< $@

.protocols/idle-inhibit-v1.client.h: $(IDLE_INHIBIT_XML)
	mkdir -p .protocols
	$(WAYLAND_SCANNER) client-header $< $@

.protocols/idle-inhibit-v1.c: $(IDLE_INHIBIT_XML)
	mkdir -p .protocols
	$(WAYLAND_SCANNER) private-code $< $@

clean:
	rm -f mainline-compositor mainline-desktop-control .protocols/test-mobile-panel-scale .protocols/mobile-rotation-touch
