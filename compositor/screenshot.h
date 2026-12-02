/* SPDX-License-Identifier: MIT */
#ifndef MAINLINE_SCREENSHOT_H
#define MAINLINE_SCREENSHOT_H

static void capture_output(struct mainline_server *server) {
	if (!server->screencopy || server->locked || server->screenshot_pid ||
			access("/usr/bin/grim", X_OK) != 0) {
		return;
	}
	struct mainline_output *output = preferred_output(server);
	const char *runtime = getenv("XDG_RUNTIME_DIR");
	if (!output || !runtime || runtime[0] != '/') {
		return;
	}
	int length = snprintf(server->screenshot_path, sizeof(server->screenshot_path),
		"%s/mainline-screenshot-%s-XXXXXX", runtime, output->wlr_output->name);
	if (length < 0 || (size_t)length + sizeof(".png") > sizeof(server->screenshot_path)) {
		return;
	}
	int image = mkstemp(server->screenshot_path);
	if (image < 0) {
		return;
	}
	pid_t child = fork();
	if (child == 0) {
		reset_child_signals();
		if (dup2(image, STDOUT_FILENO) < 0) {
			_exit(126);
		}
		if (image != STDOUT_FILENO) {
			close(image);
		}
		execl("/usr/bin/grim", "grim", "-o", output->wlr_output->name, "-", (void *)NULL);
		_exit(127);
	}
	close(image);
	if (child < 0) {
		unlink(server->screenshot_path);
		return;
	}
	server->screenshot_pid = child;
}

static void cancel_screenshot(struct mainline_server *server) {
	if (server->screenshot_pid > 0) {
		kill(server->screenshot_pid, SIGTERM);
	}
}

static void screenshot_finished(struct mainline_server *server, int status) {
	server->screenshot_pid = 0;
	if (!server->locked && WIFEXITED(status) && WEXITSTATUS(status) == 0) {
		char finished[sizeof(server->screenshot_path)];
		int length = snprintf(finished, sizeof(finished), "%s.png", server->screenshot_path);
		if (length > 0 && (size_t)length < sizeof(finished) &&
				rename(server->screenshot_path, finished) == 0) {
			wlr_log(WLR_INFO, "Saved local screenshot %s", finished);
			return;
		}
	}
	unlink(server->screenshot_path);
}

#endif
