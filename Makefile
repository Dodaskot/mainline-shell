# SPDX-License-Identifier: MIT
PREFIX ?= /usr/local
DESTDIR ?=

.PHONY: all install
all:
	$(MAKE) -C ui wayland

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
