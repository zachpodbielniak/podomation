/*
 * pod-container-module.c - Container lifecycle event source and management handler
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Watches container runtime events (podman/docker) via subprocess and
 * emits source events. Handles start/stop/restart commands.
 */

#include <podomation.h>

#include <json-glib/json-glib.h>
#include <string.h>

#include "pod-container-module.h"

/* ------------------------------------------------------------------ */
/* PodContainerModule instance                                        */
/* ------------------------------------------------------------------ */

struct _PodContainerModule
{
    PodModule parent_instance;

    gchar       *runtime;       /* "podman" or "docker" */
    gchar       *socket_path;

    GSubprocess *watcher;
    gboolean     watching;
    GCancellable *cancellable;
};

/* Forward declarations for interface inits */
static void pod_container_module_event_source_init (PodEventSourceInterface  *iface);
static void pod_container_module_event_handler_init(PodEventHandlerInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(PodContainerModule, pod_container_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE, pod_container_module_event_source_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER, pod_container_module_event_handler_init))

enum
{
    PROP_0,
    PROP_RUNTIME,
    N_PROPERTIES
};

static GParamSpec *container_properties[N_PROPERTIES] = { NULL };

/* Supported source events */
static const gchar *source_events[] = {
    "on_start", "on_stop", "on_die", "on_health", NULL
};

/* Supported handler events */
static const gchar *handler_events[] = {
    "start", "stop", "restart", NULL
};

/* ------------------------------------------------------------------ */
/* Helpers                                                            */
/* ------------------------------------------------------------------ */

static GVariant *
build_container_event_data(const gchar *container_id,
                           const gchar *container_name,
                           const gchar *image,
                           const gchar *action,
                           const gchar *status)
{
    GVariantBuilder builder;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&builder, "{sv}", "container_id",
                          g_variant_new_string(container_id != NULL ? container_id : ""));
    g_variant_builder_add(&builder, "{sv}", "container_name",
                          g_variant_new_string(container_name != NULL ? container_name : ""));
    g_variant_builder_add(&builder, "{sv}", "image",
                          g_variant_new_string(image != NULL ? image : ""));
    g_variant_builder_add(&builder, "{sv}", "action",
                          g_variant_new_string(action != NULL ? action : ""));
    g_variant_builder_add(&builder, "{sv}", "status",
                          g_variant_new_string(status != NULL ? status : ""));

    return g_variant_builder_end(&builder);
}

static const gchar *
map_action_to_event(const gchar *action)
{
    if (g_strcmp0(action, "start") == 0)
        return "on_start";
    if (g_strcmp0(action, "stop") == 0 || g_strcmp0(action, "kill") == 0)
        return "on_stop";
    if (g_strcmp0(action, "die") == 0)
        return "on_die";
    if (g_strcmp0(action, "health_status") == 0)
        return "on_health";

    return NULL;
}

static void
parse_and_emit_event(PodContainerModule *self,
                     const gchar        *json_line)
{
    JsonParser *parser;
    JsonNode   *root;
    JsonObject *obj;
    const gchar *action       = NULL;
    const gchar *container_id = NULL;
    const gchar *container_name = NULL;
    const gchar *image        = NULL;
    const gchar *status       = NULL;
    const gchar *event_name;
    GVariant    *event_data;

    if (json_line == NULL || json_line[0] == '\0')
        return;

    parser = json_parser_new();
    if (!json_parser_load_from_data(parser, json_line, -1, NULL))
    {
        g_object_unref(parser);
        return;
    }

    root = json_parser_get_root(parser);
    if (root == NULL || !JSON_NODE_HOLDS_OBJECT(root))
    {
        g_object_unref(parser);
        return;
    }

    obj = json_node_get_object(root);

    /* Podman uses "Action", Docker uses "Action" or "status" */
    if (json_object_has_member(obj, "Action"))
        action = json_object_get_string_member(obj, "Action");
    else if (json_object_has_member(obj, "status"))
        action = json_object_get_string_member(obj, "status");

    if (json_object_has_member(obj, "id"))
        container_id = json_object_get_string_member(obj, "id");
    else if (json_object_has_member(obj, "ID"))
        container_id = json_object_get_string_member(obj, "ID");

    if (json_object_has_member(obj, "Actor"))
    {
        JsonObject *actor = json_object_get_object_member(obj, "Actor");
        if (actor != NULL && json_object_has_member(actor, "Attributes"))
        {
            JsonObject *attrs = json_object_get_object_member(actor, "Attributes");
            if (attrs != NULL)
            {
                if (json_object_has_member(attrs, "name"))
                    container_name = json_object_get_string_member(attrs, "name");
                if (json_object_has_member(attrs, "image"))
                    image = json_object_get_string_member(attrs, "image");
            }
        }
    }

    if (json_object_has_member(obj, "Image"))
        image = json_object_get_string_member(obj, "Image");

    if (json_object_has_member(obj, "Status"))
        status = json_object_get_string_member(obj, "Status");
    else
        status = action;

    event_name = map_action_to_event(action);
    if (event_name != NULL)
    {
        event_data = g_variant_ref_sink(
            build_container_event_data(container_id, container_name,
                                       image, action, status));
        g_signal_emit_by_name(self, "event-fired", event_name, event_data);
        g_variant_unref(event_data);
    }

    g_object_unref(parser);
}

/* --- Async line reader callback --- */

static void pod_container_module_read_line_cb(GObject      *source_object,
                                               GAsyncResult *res,
                                               gpointer      user_data);

static void
pod_container_module_read_next_line(PodContainerModule *self,
                                    GDataInputStream   *stream)
{
    if (!self->watching)
        return;

    g_data_input_stream_read_line_async(stream,
                                         G_PRIORITY_DEFAULT,
                                         self->cancellable,
                                         pod_container_module_read_line_cb,
                                         self);
}

static void
pod_container_module_read_line_cb(GObject      *source_object,
                                   GAsyncResult *res,
                                   gpointer      user_data)
{
    PodContainerModule *self = POD_CONTAINER_MODULE(user_data);
    GDataInputStream   *stream = G_DATA_INPUT_STREAM(source_object);
    gchar              *line;
    gsize               length;
    GError             *error = NULL;

    line = g_data_input_stream_read_line_finish(stream, res, &length, &error);

    if (line == NULL)
    {
        if (error != NULL)
        {
            if (!g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
                g_warning("ContainerModule: read error: %s", error->message);
            g_error_free(error);
        }
        return;
    }

    parse_and_emit_event(self, line);
    g_free(line);

    pod_container_module_read_next_line(self, stream);
}

/* ------------------------------------------------------------------ */
/* Helper: run a container command synchronously                      */
/* ------------------------------------------------------------------ */

static gboolean
run_container_command(PodContainerModule  *self,
                      const gchar         *action,
                      const gchar         *target,
                      gchar              **stdout_out,
                      GError             **error)
{
    GSubprocess *proc;
    gchar       *stdout_buf = NULL;
    gboolean     ok;

    proc = g_subprocess_new(G_SUBPROCESS_FLAGS_STDOUT_PIPE |
                            G_SUBPROCESS_FLAGS_STDERR_PIPE,
                            error,
                            self->runtime, action, target, NULL);
    if (proc == NULL)
        return FALSE;

    ok = g_subprocess_communicate_utf8(proc, NULL, NULL,
                                        &stdout_buf, NULL, error);
    if (ok && !g_subprocess_get_successful(proc))
    {
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED,
                    "ContainerModule: %s %s exited with status %d",
                    action, target,
                    g_subprocess_get_exit_status(proc));
        ok = FALSE;
    }

    if (stdout_out != NULL)
        *stdout_out = stdout_buf;
    else
        g_free(stdout_buf);

    g_object_unref(proc);
    return ok;
}

/* ------------------------------------------------------------------ */
/* PodEventSource interface                                           */
/* ------------------------------------------------------------------ */

static gboolean
pod_container_module_start(PodEventSource  *source,
                           GMainContext    *context,
                           GError         **error)
{
    PodContainerModule *self = POD_CONTAINER_MODULE(source);
    GInputStream       *stdout_stream;
    GDataInputStream   *data_stream;
    const gchar        *format_arg;

    (void)context;

    if (self->watching)
        return TRUE;

    /* Podman and Docker use different --format flags */
    if (g_strcmp0(self->runtime, "docker") == 0)
        format_arg = "{{json .}}";
    else
        format_arg = "json";

    self->cancellable = g_cancellable_new();

    self->watcher = g_subprocess_new(G_SUBPROCESS_FLAGS_STDOUT_PIPE |
                                     G_SUBPROCESS_FLAGS_STDERR_SILENCE,
                                     error,
                                     self->runtime, "events",
                                     "--format", format_arg,
                                     NULL);
    if (self->watcher == NULL)
    {
        g_clear_object(&self->cancellable);
        return FALSE;
    }

    self->watching = TRUE;

    stdout_stream = g_subprocess_get_stdout_pipe(self->watcher);
    data_stream   = g_data_input_stream_new(stdout_stream);

    pod_container_module_read_next_line(self, data_stream);

    /* data_stream holds a ref on stdout_stream; we let it float
     * (the async callback chain keeps it alive) */

    return TRUE;
}

static void
pod_container_module_stop(PodEventSource *source)
{
    PodContainerModule *self = POD_CONTAINER_MODULE(source);

    if (self->cancellable != NULL)
        g_cancellable_cancel(self->cancellable);

    if (self->watcher != NULL && self->watching)
        g_subprocess_force_exit(self->watcher);

    self->watching = FALSE;
    g_clear_object(&self->watcher);
    g_clear_object(&self->cancellable);
}

static PodEventKind
pod_container_module_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_CONTAINER;
}

static const gchar *const *
pod_container_module_get_supported_events(PodEventSource *source)
{
    (void)source;
    return source_events;
}

static void
pod_container_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                = pod_container_module_start;
    iface->stop                 = pod_container_module_stop;
    iface->get_event_kind       = pod_container_module_get_event_kind;
    iface->get_supported_events = pod_container_module_get_supported_events;
}

/* ------------------------------------------------------------------ */
/* PodEventHandler interface                                          */
/* ------------------------------------------------------------------ */

static gboolean
pod_container_module_handle_event(PodEventHandler  *handler,
                                  const gchar      *event_name,
                                  GVariant         *event_data,
                                  GVariant         *params,
                                  GVariant        **result)
{
    PodContainerModule *self = POD_CONTAINER_MODULE(handler);
    const gchar        *target = NULL;
    GError             *error  = NULL;
    gboolean            success;
    gchar              *stdout_buf = NULL;

    (void)event_data;

    g_return_val_if_fail(event_name != NULL, FALSE);

    if (params != NULL && g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE))
    {
        gsize n_children = g_variant_n_children(params);
        if (n_children >= 1)
        {
            GVariant *v0 = g_variant_get_child_value(params, 0);
            if (g_variant_is_of_type(v0, G_VARIANT_TYPE_STRING))
                target = g_variant_get_string(v0, NULL);
            g_variant_unref(v0);
        }
    }

    if (target == NULL || target[0] == '\0')
    {
        g_warning("ContainerModule: %s requires a target parameter", event_name);
        if (result != NULL)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "error",
                                  g_variant_new_string("missing target parameter"));
            *result = g_variant_builder_end(&rb);
        }
        return FALSE;
    }

    if (g_strcmp0(event_name, "start") == 0)
    {
        /* target is image_name for start; use "run -d" */
        GSubprocess *proc;

        proc = g_subprocess_new(G_SUBPROCESS_FLAGS_STDOUT_PIPE |
                                G_SUBPROCESS_FLAGS_STDERR_PIPE,
                                &error,
                                self->runtime, "run", "-d", target, NULL);
        if (proc == NULL)
        {
            g_warning("ContainerModule: start failed: %s", error->message);
            if (result != NULL)
            {
                GVariantBuilder rb;

                g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
                g_variant_builder_add(&rb, "{sv}", "started",
                                      g_variant_new_boolean(FALSE));
                g_variant_builder_add(&rb, "{sv}", "error",
                                      g_variant_new_string(error->message));
                *result = g_variant_builder_end(&rb);
            }
            g_error_free(error);
            return FALSE;
        }

        success = g_subprocess_communicate_utf8(proc, NULL, NULL,
                                                 &stdout_buf, NULL, &error);
        if (success)
            success = g_subprocess_get_successful(proc);

        if (result != NULL)
        {
            GVariantBuilder rb;
            gchar *cid = NULL;

            if (stdout_buf != NULL)
                cid = g_strstrip(g_strdup(stdout_buf));

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "container_id",
                                  g_variant_new_string(cid != NULL ? cid : ""));
            g_variant_builder_add(&rb, "{sv}", "started",
                                  g_variant_new_boolean(success));
            *result = g_variant_builder_end(&rb);

            g_free(cid);
        }

        g_free(stdout_buf);
        g_clear_error(&error);
        g_object_unref(proc);
        return success;
    }
    else if (g_strcmp0(event_name, "stop") == 0)
    {
        success = run_container_command(self, "stop", target, NULL, &error);

        if (result != NULL)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "container_id",
                                  g_variant_new_string(target));
            g_variant_builder_add(&rb, "{sv}", "stopped",
                                  g_variant_new_boolean(success));
            *result = g_variant_builder_end(&rb);
        }

        g_clear_error(&error);
        return success;
    }
    else if (g_strcmp0(event_name, "restart") == 0)
    {
        success = run_container_command(self, "restart", target, NULL, &error);

        if (result != NULL)
        {
            GVariantBuilder rb;

            g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
            g_variant_builder_add(&rb, "{sv}", "container_id",
                                  g_variant_new_string(target));
            g_variant_builder_add(&rb, "{sv}", "restarted",
                                  g_variant_new_boolean(success));
            *result = g_variant_builder_end(&rb);
        }

        g_clear_error(&error);
        return success;
    }

    g_warning("ContainerModule: unsupported event '%s'", event_name);
    if (result != NULL)
        *result = NULL;
    return FALSE;
}

static const gchar *const *
pod_container_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return handler_events;
}

static const PodHandlerParamInfo *
pod_container_module_get_handler_params(PodEventHandler *self,
                                        const gchar     *handler_name,
                                        guint           *n_params)
{
	static const PodHandlerParamInfo start_params[] = {
		{ "target", "string", "Image name to start a container from", TRUE }
	};
	static const PodHandlerParamInfo stop_params[] = {
		{ "target", "string", "Container name or ID to stop", TRUE }
	};
	static const PodHandlerParamInfo restart_params[] = {
		{ "target", "string", "Container name or ID to restart", TRUE }
	};

	(void)self;

	if (g_strcmp0(handler_name, "start") == 0)
	{
		*n_params = G_N_ELEMENTS(start_params);
		return start_params;
	}
	else if (g_strcmp0(handler_name, "stop") == 0)
	{
		*n_params = G_N_ELEMENTS(stop_params);
		return stop_params;
	}
	else if (g_strcmp0(handler_name, "restart") == 0)
	{
		*n_params = G_N_ELEMENTS(restart_params);
		return restart_params;
	}

	*n_params = 0;
	return NULL;
}

static void
pod_container_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event           = pod_container_module_handle_event;
    iface->get_supported_handlers = pod_container_module_get_supported_handlers;
    iface->get_handler_params     = pod_container_module_get_handler_params;
}

/* ------------------------------------------------------------------ */
/* PodModule virtual method overrides                                 */
/* ------------------------------------------------------------------ */

static const gchar *
pod_container_module_get_name(PodModule *module)
{
    (void)module;
    return "container_event";
}

static const gchar *
pod_container_module_get_description(PodModule *module)
{
    (void)module;
    return "Container lifecycle event source and management handler";
}

static const gchar *
pod_container_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  container:\n"
        "    enabled: false\n"
        "    runtime: \"podman\"\n"
        "    socket_path: \"\"\n";
}

static const gchar *
pod_container_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  container_event:\n"
        "    enabled: true\n"
        "    runtime: \"podman\"           # \"podman\" or \"docker\"\n"
        "    socket_path: \"\"             # Override default socket path\n"
        "\n"
        "EVENTS (source)\n"
        "  on_start          Container started\n"
        "    Data: container_id (string), container_name (string),\n"
        "          image (string), action (string), status (string)\n"
        "\n"
        "  on_stop           Container stopped\n"
        "    Data: same as on_start\n"
        "\n"
        "  on_die            Container died (exited)\n"
        "    Data: same as on_start\n"
        "\n"
        "  on_health         Container health check status change\n"
        "    Data: same as on_start\n"
        "\n"
        "HANDLERS\n"
        "  start             Start/create a container from an image\n"
        "    Params: target (string, required — image name)\n"
        "\n"
        "  stop              Stop a running container\n"
        "    Params: target (string, required — container name or ID)\n"
        "\n"
        "  restart           Restart a container\n"
        "    Params: target (string, required — container name or ID)\n"
        "\n"
        "EXAMPLES\n"
        "  # Log container lifecycle events\n"
        "  pod containers = container_event->new();\n"
        "  containers->on_start => log->write_info(\"started: {container_name}\");\n"
        "  containers->on_die => log->write_error(\"died: {container_name}\");\n"
        "\n"
        "  # Auto-restart a critical container when it dies\n"
        "  containers->on_die => container_event->restart(\"{container_id}\");\n"
        "\n"
        "  # Notify on health check failures\n"
        "  containers->on_health\n"
        "    => gotify->send_message(\"{container_name}\", \"title: Health Alert\", \"priority: 8\");\n"
        "\n"
        "NOTES\n"
        "  - Monitors container events via the Podman/Docker socket API.\n"
        "  - Default socket: /run/podman/podman.sock (Podman) or\n"
        "    /var/run/docker.sock (Docker).\n"
        "  - Events are filtered to container lifecycle types only.\n"
        "  - The start handler creates and runs a new container from an image.\n";
}

static gboolean
pod_container_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_container_module_deactivate(PodModule *module)
{
    PodEventSourceInterface *iface = POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(module));
    if (iface->stop != NULL)
        iface->stop(POD_EVENT_SOURCE(module));
}

static void
pod_container_module_configure_impl(PodModule *module,
                                     gpointer   config)
{
    PodContainerModule *self;
    PodConfig          *cfg;
    PodContainerConfig *cc;

    if (config == NULL)
        return;

    self = POD_CONTAINER_MODULE(module);
    cfg  = POD_CONFIG(config);
    cc   = &cfg->modules.container;

    if (cc->runtime != NULL)
    {
        g_free(self->runtime);
        self->runtime = g_strdup(cc->runtime);
    }

    if (cc->socket_path != NULL)
    {
        g_free(self->socket_path);
        self->socket_path = g_strdup(cc->socket_path);
    }
}

static PodModule *
pod_container_module_create_instance(PodModule   *self,
                                      const gchar *constructor_name,
                                      GPtrArray   *constructor_args)
{
    (void)self;
    (void)constructor_name;
    (void)constructor_args;

    return POD_MODULE(pod_container_module_new());
}

/* ------------------------------------------------------------------ */
/* GObject overrides                                                  */
/* ------------------------------------------------------------------ */

static void
pod_container_module_get_property(GObject    *object,
                                   guint       prop_id,
                                   GValue     *value,
                                   GParamSpec *pspec)
{
    PodContainerModule *self = POD_CONTAINER_MODULE(object);

    switch (prop_id)
    {
    case PROP_RUNTIME:
        g_value_set_string(value, self->runtime);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_container_module_set_property(GObject      *object,
                                   guint         prop_id,
                                   const GValue *value,
                                   GParamSpec   *pspec)
{
    PodContainerModule *self = POD_CONTAINER_MODULE(object);

    switch (prop_id)
    {
    case PROP_RUNTIME:
        g_free(self->runtime);
        self->runtime = g_value_dup_string(value);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_container_module_dispose(GObject *object)
{
    PodContainerModule *self = POD_CONTAINER_MODULE(object);

    if (self->cancellable != NULL)
        g_cancellable_cancel(self->cancellable);

    if (self->watcher != NULL && self->watching)
    {
        g_subprocess_force_exit(self->watcher);
        self->watching = FALSE;
    }
    g_clear_object(&self->watcher);
    g_clear_object(&self->cancellable);

    G_OBJECT_CLASS(pod_container_module_parent_class)->dispose(object);
}

static void
pod_container_module_finalize(GObject *object)
{
    PodContainerModule *self = POD_CONTAINER_MODULE(object);

    g_free(self->runtime);
    g_free(self->socket_path);

    G_OBJECT_CLASS(pod_container_module_parent_class)->finalize(object);
}

/* ------------------------------------------------------------------ */
/* Class and instance init                                            */
/* ------------------------------------------------------------------ */

static void
pod_container_module_class_init(PodContainerModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->get_property = pod_container_module_get_property;
    object_class->set_property = pod_container_module_set_property;
    object_class->dispose      = pod_container_module_dispose;
    object_class->finalize     = pod_container_module_finalize;

    module_class->get_name        = pod_container_module_get_name;
    module_class->get_description    = pod_container_module_get_description;
    module_class->get_config_example = pod_container_module_get_config_example;
    module_class->get_help           = pod_container_module_get_help;
    module_class->activate           = pod_container_module_activate;
    module_class->deactivate      = pod_container_module_deactivate;
    module_class->configure       = pod_container_module_configure_impl;
    module_class->create_instance = pod_container_module_create_instance;

    /**
     * PodContainerModule:runtime:
     *
     * The container runtime to use ("podman" or "docker").
     */
    container_properties[PROP_RUNTIME] =
        g_param_spec_string("runtime",
                            "Runtime",
                            "Container runtime (podman or docker)",
                            "podman",
                            G_PARAM_READWRITE |
                            G_PARAM_CONSTRUCT |
                            G_PARAM_STATIC_STRINGS);

    g_object_class_install_properties(object_class, N_PROPERTIES,
                                      container_properties);
}

static void
pod_container_module_init(PodContainerModule *self)
{
    self->runtime     = g_strdup("podman");
    self->socket_path = NULL;
    self->watcher     = NULL;
    self->watching    = FALSE;
    self->cancellable = NULL;
}

/* ------------------------------------------------------------------ */
/* Public API                                                         */
/* ------------------------------------------------------------------ */

PodContainerModule *
pod_container_module_new(void)
{
    return g_object_new(POD_TYPE_CONTAINER_MODULE, NULL);
}

G_MODULE_EXPORT GType
pod_module_register(void)
{
    return POD_TYPE_CONTAINER_MODULE;
}
