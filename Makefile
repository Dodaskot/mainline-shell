# SPDX-License-Identifier: MIT
PREFIX ?= /usr/local
DESTDIR ?=

.PHONY: all install compositor install-compositor install-desktop install-mobile
all:
	$(MAKE) -C ui wayland

compositor:
	$(MAKE) -C compositor

install-compositor: compositor
	install -Dm755 compositor/mainline-compositor $(DESTDIR)$(PREFIX)/lib/mainline-shell/mainline-compositor
	install -Dm755 compositor/mainline-desktop-control $(DESTDIR)$(PREFIX)/lib/mainline-shell/mainline-desktop-control
	install -Dm755 shell/session/mainline-xwayland-launch $(DESTDIR)$(PREFIX)/lib/mainline-shell/mainline-xwayland-launch
	install -Dm755 shell/session/native-session-start $(DESTDIR)$(PREFIX)/lib/mainline-shell/native-session-start
	@if [ -f compositor/mainline-overview-bridge.so ]; then \
		install -Dm755 compositor/mainline-overview-bridge.so $(DESTDIR)$(PREFIX)/lib/mainline-shell/mainline-overview-bridge.so; \
	fi
	install -Dm644 compositor/LICENSE.tinywl $(DESTDIR)$(PREFIX)/share/licenses/mainline-shell/LICENSE.tinywl

install-desktop: all compositor
	@if [ -n "$(DESTDIR)" ]; then \
		sh packaging/mainline-shell/stage.sh "$(DESTDIR)" "$(PREFIX)" desktop; \
	else \
		set -eu; \
		stage=$$(mktemp -d); \
		trap 'rm -rf -- "$$stage"' EXIT; \
		sh packaging/mainline-shell/stage.sh "$$stage" "$(PREFIX)" desktop; \
		(cd "$$stage" && tar -cf - .) | tar -xf - -C / --no-same-owner --no-overwrite-dir; \
	fi

install-mobile: all compositor
	@if [ -n "$(DESTDIR)" ]; then \
		sh packaging/mainline-shell/stage-mobile.sh "$(DESTDIR)" "$(PREFIX)"; \
	else \
		set -eu; \
		stage=$$(mktemp -d); \
		trap 'rm -rf -- "$$stage"' EXIT; \
		sh packaging/mainline-shell/stage-mobile.sh "$$stage" "$(PREFIX)"; \
		(cd "$$stage" && tar -cf - .) | tar -xf - -C / --no-same-owner --no-overwrite-dir; \
	fi

install: all
	@if [ -n "$(DESTDIR)" ]; then \
		sh packaging/mainline-shell/stage.sh "$(DESTDIR)" "$(PREFIX)"; \
	else \
		set -eu; \
		stage=$$(mktemp -d); \
		trap 'rm -rf -- "$$stage"' EXIT; \
		sh packaging/mainline-shell/stage.sh "$$stage" "$(PREFIX)"; \
		(cd "$$stage" && tar -cf - .) | tar -xf - -C / --no-same-owner --no-overwrite-dir; \
	fi
