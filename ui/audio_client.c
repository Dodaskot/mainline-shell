/* SPDX-License-Identifier: MIT */
/* Native PipeWire controls via WirePlumber's mixer and default-node libraries.
 * Using the same mixer policy as the session manager preserves hardware-route
 * controls, cubic volume, and per-channel balance. No external CLI is run. */
#include <wp/wp.h>
#include <json-c/json.h>
#include <errno.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct operation {
    GMainLoop *loop;
    gboolean ok;
};

#ifndef MAINLINE_WP04
static void loaded(GObject *source, GAsyncResult *result, gpointer data) {
    struct operation *op = data;
    g_autoptr(GError) error = NULL;
    op->ok = wp_core_load_component_finish(WP_CORE(source), result, &error);
    if (error) fprintf(stderr, "%s\n", error->message);
    g_main_loop_quit(op->loop);
}

#endif

static void activated(GObject *source, GAsyncResult *result, gpointer data) {
    struct operation *op = data;
    g_autoptr(GError) error = NULL;
    op->ok = wp_object_activate_finish(WP_OBJECT(source), result, &error);
    if (error) fprintf(stderr, "%s\n", error->message);
    g_main_loop_quit(op->loop);
}

static void synced(GObject *source, GAsyncResult *result, gpointer data) {
    struct operation *op = data;
    g_autoptr(GError) error = NULL;
    op->ok = wp_core_sync_finish(WP_CORE(source), result, &error);
    if (error) fprintf(stderr, "%s\n", error->message);
    g_main_loop_quit(op->loop);
}

static void installed(WpObjectManager *manager, gpointer data) {
    (void)manager;
    struct operation *op = data;
    op->ok = TRUE;
    g_main_loop_quit(op->loop);
}

static gboolean timed_out(gpointer data) {
    (void)data;
    fputs("The audio service did not respond.\n", stderr);
    exit(1);
}

static WpPlugin *plugin(WpCore *core, struct operation *op, const char *name) {
    g_autofree char *module = g_strdup_printf("libwireplumber-module-%s", name);
    op->ok = FALSE;
#ifdef MAINLINE_WP04
    g_autoptr(GError) error = NULL;
    if (!wp_core_load_component(core, module, "module", NULL, &error)) {
        if (error) fprintf(stderr, "%s\n", error->message);
        return NULL;
    }
#else
    wp_core_load_component(core, module, "module", NULL, NULL, NULL, loaded, op);
    g_main_loop_run(op->loop);
    if (!op->ok) return NULL;
#endif
    WpPlugin *result = wp_plugin_find(core, name);
    if (!result) return NULL;
    if (!strcmp(name, "mixer-api")) g_object_set(result, "scale", 1, NULL);
    op->ok = FALSE;
    wp_object_activate(WP_OBJECT(result), WP_PLUGIN_FEATURE_ENABLED, NULL, activated, op);
    g_main_loop_run(op->loop);
    if (!op->ok) g_clear_object(&result);
    return result;
}

static gboolean number(const char *text, uint64_t max, uint64_t *value) {
    if (!text || !*text || strspn(text, "0123456789") != strlen(text)) return FALSE;
    errno = 0;
    char *end;
    uint64_t parsed = strtoull(text, &end, 10);
    if (errno || *end || parsed > max) return FALSE;
    *value = parsed;
    return TRUE;
}

static json_object *level(WpPlugin *mixer, uint32_t id) {
    if (id == UINT32_MAX) return NULL;
    g_autoptr(GVariant) value = NULL;
    g_signal_emit_by_name(mixer, "get-volume", id, &value);
    double volume = 0;
    gboolean mute = FALSE;
    if (!value || !g_variant_lookup(value, "volume", "d", &volume) ||
        !g_variant_lookup(value, "mute", "b", &mute) || !isfinite(volume) || volume < 0 ||
        volume > 100) return NULL;
    json_object *row = json_object_new_object();
    json_object_object_add(row, "percent", json_object_new_int((int)lround(volume * 100)));
    json_object_object_add(row, "muted", json_object_new_boolean(mute));
    return row;
}

static void identity(json_object *row, uint32_t id, const char *serial, const char *name) {
    char text[32];
    snprintf(text, sizeof(text), "%u", id);
    json_object_object_add(row, "id", json_object_new_string(text));
    json_object_object_add(row, "serial", json_object_new_string(serial));
    json_object_object_add(row, "name", json_object_new_string(name));
}

static const char *first_property(WpProperties *props, const char *a, const char *b, const char *c) {
    const char *value = wp_properties_get(props, a);
    if (!value || !*value) value = wp_properties_get(props, b);
    if (!value || !*value) value = wp_properties_get(props, c);
    return value;
}

static gboolean set_level(WpPlugin *mixer, uint32_t id, gboolean mute, uint64_t value) {
    if (id == UINT32_MAX) return FALSE;
    GVariantBuilder builder;
    g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
    if (mute) g_variant_builder_add(&builder, "{sv}", "mute", g_variant_new_boolean(value != 0));
    else g_variant_builder_add(&builder, "{sv}", "volume", g_variant_new_double((double)value / 100));
    g_autoptr(GVariant) request = g_variant_ref_sink(g_variant_builder_end(&builder));
    gboolean ok = FALSE;
    g_signal_emit_by_name(mixer, "set-volume", id, request, &ok);
    return ok;
}

enum action { SNAPSHOT, MASTER_VOLUME, MASTER_MUTE, OUTPUT, STREAM, STREAM_MUTE };


static int usage(void) {
    fputs("Usage: mainline-shell-audio snapshot | master-volume PERCENT | master-mute 0/1 | output ID SERIAL | stream ID SERIAL PERCENT | mute ID SERIAL 0/1\n", stderr);
    return 2;
}

int main(int argc, char **argv) {
    enum action action;
    uint64_t id = 0, serial = 0, value = 0;
    if (argc == 2 && !strcmp(argv[1], "snapshot")) action = SNAPSHOT;
    else if (argc == 3 && !strcmp(argv[1], "master-volume") && number(argv[2], 100, &value)) action = MASTER_VOLUME;
    else if (argc == 3 && !strcmp(argv[1], "master-mute") && number(argv[2], 1, &value)) action = MASTER_MUTE;
    else if (argc == 4 && !strcmp(argv[1], "output") &&
        number(argv[2], UINT32_MAX - 1, &id) && number(argv[3], UINT64_MAX, &serial)) action = OUTPUT;
    else if (argc == 5 && number(argv[2], UINT32_MAX - 1, &id) && number(argv[3], UINT64_MAX, &serial)) {
        if (!strcmp(argv[1], "stream") && number(argv[4], 100, &value)) action = STREAM;
        else if (!strcmp(argv[1], "mute") && number(argv[4], 1, &value)) action = STREAM_MUTE;
        else return usage();
    } else return usage();

    wp_init(WP_INIT_ALL);
    g_autoptr(GMainLoop) loop = g_main_loop_new(NULL, FALSE);
    struct operation op = {loop, FALSE};
    guint timer = g_timeout_add(3500, timed_out, NULL);
#ifdef MAINLINE_WP04
    g_autoptr(WpCore) core = wp_core_new(NULL, NULL);
#else
    g_autoptr(WpCore) core = wp_core_new(NULL, NULL, NULL);
#endif
    if (!wp_core_connect(core)) return 1;
    g_autoptr(WpPlugin) defaults = plugin(core, &op, "default-nodes-api");
    g_autoptr(WpPlugin) mixer = plugin(core, &op, "mixer-api");
    if (!defaults || !mixer) return 1;
    g_autoptr(WpObjectManager) manager = wp_object_manager_new();
    wp_object_manager_add_interest(manager, WP_TYPE_NODE, NULL);
    wp_object_manager_request_object_features(manager, WP_TYPE_NODE, WP_PIPEWIRE_OBJECT_FEATURES_MINIMAL);
    g_signal_connect(manager, "installed", G_CALLBACK(installed), &op);
    op.ok = FALSE;
    wp_core_install_object_manager(core, manager);
    if (!wp_object_manager_is_installed(manager)) g_main_loop_run(loop);
    if (!wp_object_manager_is_installed(manager)) return 1;

    uint32_t default_id = UINT32_MAX;
    g_signal_emit_by_name(defaults, "get-default-node", "Audio/Sink", &default_id);
    gboolean ok = FALSE, found = FALSE;
    if (action == MASTER_VOLUME || action == MASTER_MUTE) {
        ok = set_level(mixer, default_id, action == MASTER_MUTE, value);
    } else {
        json_object *snapshot = NULL, *outputs = NULL, *rows = NULL;
        if (action == SNAPSHOT) {
            snapshot = json_object_new_object();
            outputs = json_object_new_array();
            rows = json_object_new_array();
            json_object_object_add(snapshot, "sound", level(mixer, default_id));
            json_object_object_add(snapshot, "outputs", outputs);
            json_object_object_add(snapshot, "rows", rows);
        }
        g_autoptr(WpIterator) iter = wp_object_manager_new_iterator(manager);
        GValue item = G_VALUE_INIT;
        while (wp_iterator_next(iter, &item)) {
            WpNode *node = g_value_get_object(&item);
            g_autoptr(WpProperties) props = wp_pipewire_object_get_properties(WP_PIPEWIRE_OBJECT(node));
            const char *klass = wp_properties_get(props, "media.class");
            const char *object_serial = wp_properties_get(props, "object.serial");
            uint64_t serial_number;
            uint32_t node_id = wp_proxy_get_bound_id(WP_PROXY(node));
            gboolean sink = klass && !strcmp(klass, "Audio/Sink");
            gboolean stream = klass && !strcmp(klass, "Stream/Output/Audio");
            if ((sink || stream) && number(object_serial, UINT64_MAX, &serial_number)) {
                if (action == SNAPSHOT) {
                    const char *name = sink ?
                        first_property(props, "node.description", "node.nick", "node.name") :
                        first_property(props, "application.name", "application.process.binary", "node.name");
                    json_object *row = name && *name ? (sink ? json_object_new_object() : level(mixer, node_id)) : NULL;
                    if (row) {
                        identity(row, node_id, object_serial, name);
                        if (sink) {
                            json_object_object_add(row, "selected", json_object_new_boolean(node_id == default_id));
                            json_object_array_add(outputs, row);
                        } else json_object_array_add(rows, row);
                    }
                } else if (node_id == id && serial_number == serial &&
                           ((action == OUTPUT && sink) || (action != OUTPUT && stream))) {
                    found = TRUE;
                    if (action == OUTPUT) {
                        const char *name = wp_properties_get(props, "node.name");
                        if (name && *name)
                            g_signal_emit_by_name(defaults, "set-default-configured-node-name", "Audio/Sink", name, &ok);
                    } else ok = set_level(mixer, node_id, action == STREAM_MUTE, value);
                }
            }
            g_value_unset(&item);
        }
        if (snapshot) {
            puts(json_object_to_json_string_ext(snapshot, JSON_C_TO_STRING_PLAIN));
            json_object_put(snapshot);
            g_source_remove(timer);
            return 0;
        }
        if (!found) {
            fputs("The selected audio node changed.\n", stderr);
            return 2;
        }
    }
    if (!ok) {
        fputs("The audio service rejected the change.\n", stderr);
        return 1;
    }
    op.ok = FALSE;
    if (!wp_core_sync(core, NULL, synced, &op)) return 1;
    g_main_loop_run(loop);
    g_source_remove(timer);
    return op.ok ? 0 : 1;

}
