/*
 * pod-octoprint-module.c - OctoPrint module: helpers + GObject boilerplate
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Polls the OctoPrint REST API (/api/job) and emits events for print state
 * transitions.  Control actions (pause, resume, cancel, set_temp) are in
 * pod-octoprint-handler.c.  The poll/apply state machine is in
 * pod-octoprint-source.c.
 */

#include <podomation.h>
#include <json-glib/json-glib.h>
#include <string.h>

#include "pod-octoprint-private.h"

/* ------------------------------------------------------------------ */
/* OctoPrint /api/job JSON parsing                                    */
/* ------------------------------------------------------------------ */

/*
 * pod_octoprint_parse - parse an /api/job response body into *out.
 *
 * The caller must g_free(out->state) and g_free(out->job_name) when done.
 * Returns TRUE when at least a state string was extracted.
 *
 * Sample response:
 * {
 *   "state": "Printing",
 *   "job":   { "file": { "name": "benchy.gcode" } },
 *   "progress": { "completion": 42.5, "printTimeLeft": 3600 }
 * }
 */
gboolean
pod_octoprint_parse(const gchar *json, gsize len, OctoStatus *out)
{
    JsonParser *parser;
    JsonNode   *root;
    JsonObject *r;
    JsonObject *job_obj;
    JsonObject *file_obj;
    JsonObject *progress;
    JsonNode   *completion_node;
    JsonNode   *time_left_node;
    gboolean    ok = FALSE;

    out->state      = NULL;
    out->job_name   = NULL;
    out->completion = 0.0;
    out->time_left  = -1;

    parser = json_parser_new();
    if (!json_parser_load_from_data(parser, json, (gssize)len, NULL))
    {
        g_object_unref(parser);
        return FALSE;
    }

    root = json_parser_get_root(parser);
    if (root == NULL || !JSON_NODE_HOLDS_OBJECT(root))
        goto done;

    r = json_node_get_object(root);

    if (json_object_has_member(r, "state"))
    {
        out->state = g_strdup(json_object_get_string_member(r, "state"));
        ok = TRUE;
    }

    if (json_object_has_member(r, "job"))
    {
        job_obj = json_object_get_object_member(r, "job");
        if (job_obj != NULL && json_object_has_member(job_obj, "file"))
        {
            file_obj = json_object_get_object_member(job_obj, "file");
            if (file_obj != NULL && json_object_has_member(file_obj, "name"))
                out->job_name = g_strdup(
                    json_object_get_string_member(file_obj, "name"));
        }
    }

    if (json_object_has_member(r, "progress"))
    {
        progress = json_object_get_object_member(r, "progress");
        if (progress != NULL)
        {
            completion_node = json_object_get_member(progress, "completion");
            if (completion_node != NULL &&
                JSON_NODE_TYPE(completion_node) == JSON_NODE_VALUE &&
                json_node_get_value_type(completion_node) != G_TYPE_INVALID)
            {
                out->completion =
                    json_object_get_double_member_with_default(
                        progress, "completion", 0.0);
            }

            time_left_node = json_object_get_member(progress, "printTimeLeft");
            if (time_left_node != NULL &&
                JSON_NODE_TYPE(time_left_node) == JSON_NODE_VALUE &&
                json_node_get_value_type(time_left_node) != G_TYPE_INVALID)
            {
                out->time_left = (gint)
                    json_object_get_int_member_with_default(
                        progress, "printTimeLeft", -1);
            }
        }
    }

done:
    g_object_unref(parser);
    return ok;
}

/* ------------------------------------------------------------------ */
/* Cached status -> GVariant                                          */
/* ------------------------------------------------------------------ */

GVariant *
pod_octoprint_status_variant(PodOctoprintModule *self)
{
    GVariantBuilder b;
    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "state",
                          pod_variant_new_string_lossy(
                              self->cur.state != NULL ? self->cur.state : ""));
    g_variant_builder_add(&b, "{sv}", "job",
                          pod_variant_new_string_lossy(
                              self->cur.job_name != NULL
                                  ? self->cur.job_name : ""));
    g_variant_builder_add(&b, "{sv}", "completion",
                          g_variant_new_double(self->cur.completion));
    g_variant_builder_add(&b, "{sv}", "time_left",
                          g_variant_new_int32(self->cur.time_left));
    return g_variant_ref_sink(g_variant_builder_end(&b));
}

/* ------------------------------------------------------------------ */
/* GObject type registration                                          */
/* ------------------------------------------------------------------ */

G_DEFINE_FINAL_TYPE_WITH_CODE(PodOctoprintModule, pod_octoprint_module,
    POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE,
                          pod_octoprint_module_event_source_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          pod_octoprint_module_event_handler_init))

enum
{
    PROP_0,
    PROP_BASE_URL,
    PROP_API_KEY,
    PROP_POLL_SECONDS,
    N_OCTOPRINT_PROPERTIES
};

static GParamSpec *octoprint_properties[N_OCTOPRINT_PROPERTIES] = { NULL };

static const gchar *
pod_octoprint_module_get_name(PodModule *module)
{
    (void)module;
    return "octoprint";
}

static const gchar *
pod_octoprint_module_get_description(PodModule *module)
{
    (void)module;
    return "OctoPrint 3D-printer monitor + control (REST API)";
}

static const gchar *
pod_octoprint_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  octoprint:\n"
        "    enabled: true\n";
}

static const gchar *
pod_octoprint_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  octoprint:\n"
        "    enabled: true\n"
        "\n"
        "CONSTRUCTOR\n"
        "  new(base_url, api_key, [poll_seconds])\n"
        "    base_url     (string, required): OctoPrint base URL, e.g. "
                                             "\"http://octopi.local\"\n"
        "    api_key      (string, required): OctoPrint API key\n"
        "    poll_seconds (integer, optional): poll cadence. Default: 10 s.\n"
        "\n"
        "BACKEND\n"
        "  GET <base_url>/api/job with header X-Api-Key: <api_key>.\n"
        "  Parses state, job file name, completion %, and printTimeLeft.\n"
        "\n"
        "EVENTS (source)\n"
        "  on_print_started   State transitions to \"Printing\"\n"
        "  on_print_done      State transitions from \"Printing\" to "
                             "\"Operational\"\n"
        "  on_print_failed    State becomes \"Error\", \"Cancelling\", or "
                             "\"Cancelled\"\n"
        "  on_print_progress  Every poll while state == \"Printing\"\n"
        "  on_print_paused    State becomes \"Paused\"\n"
        "    Data: state, job (filename), completion (%), time_left (s)\n"
        "\n"
        "HANDLERS\n"
        "  pause       POST /api/job  {\"command\":\"pause\","
                                     "\"action\":\"pause\"}\n"
        "  resume      POST /api/job  {\"command\":\"pause\","
                                     "\"action\":\"resume\"}\n"
        "  cancel      POST /api/job  {\"command\":\"cancel\"}\n"
        "  get_status  Return cached status (no network)\n"
        "  set_temp    POST /api/printer/tool  tool + temp params\n"
        "\n"
        "EXAMPLES\n"
        "  pod printer = octoprint->new(\"http://octopi.local\", \"APIKEY\");\n"
        "  printer->on_print_done\n"
        "      => ntfy->publish(\"Print finished: {event->job}\");\n"
        "  printer->on_print_failed\n"
        "      => power->off(\"printer_outlet\");\n"
        "  printer->on_print_progress\n"
        "      => log->write_info(\"{event->job} {event->completion}%\");\n"
        "\n"
        "NOTES\n"
        "  - pause/resume/cancel/set_temp control a real printer. Use with care.\n"
        "  - on_print_done fires on Printing->Operational regardless of "
            "completion %.\n"
        "  - on_print_progress fires every poll while printing.\n";
}

static gboolean
pod_octoprint_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_octoprint_module_deactivate(PodModule *module)
{
    PodOctoprintModule *self = POD_OCTOPRINT_MODULE(module);
    if (self->monitoring)
    {
        PodEventSourceInterface *iface =
            POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(self));
        if (iface->stop != NULL)
            iface->stop(POD_EVENT_SOURCE(self));
    }
}

static void
pod_octoprint_module_configure(PodModule *module, gpointer config)
{
    (void)module;
    (void)config;
}

static PodModule *
pod_octoprint_module_create_instance(PodModule   *self,
                                     const gchar *constructor_name,
                                     GPtrArray   *constructor_args)
{
    const gchar *base_url = "";
    const gchar *api_key  = "";
    guint        poll     = OCTOPRINT_DEFAULT_POLL_SECONDS;

    (void)self;
    (void)constructor_name;

    if (constructor_args != NULL && constructor_args->len > 0)
        base_url = g_ptr_array_index(constructor_args, 0);
    if (constructor_args != NULL && constructor_args->len > 1)
        api_key = g_ptr_array_index(constructor_args, 1);
    if (constructor_args != NULL && constructor_args->len > 2)
    {
        guint64 v = g_ascii_strtoull(
            g_ptr_array_index(constructor_args, 2), NULL, 10);
        if (v > 0 && v <= G_MAXUINT)
            poll = (guint)v;
    }

    return POD_MODULE(g_object_new(POD_TYPE_OCTOPRINT_MODULE,
                                   "base-url",      base_url,
                                   "api-key",       api_key,
                                   "poll-seconds",  poll,
                                   NULL));
}

static const PodConstructorParamInfo octoprint_constructor_params[] = {
    { "base_url",      "string",  "OctoPrint base URL (e.g. http://octopi.local)", TRUE  },
    { "api_key",       "string",  "OctoPrint API key",                             TRUE  },
    { "poll_seconds",  "integer", "Poll cadence in seconds. Default: 10.",          FALSE }
};

static const PodConstructorParamInfo *
pod_octoprint_module_get_constructor_params(PodModule *self, guint *n_params)
{
    (void)self;
    *n_params = G_N_ELEMENTS(octoprint_constructor_params);
    return octoprint_constructor_params;
}

static void
pod_octoprint_module_get_property(GObject *object, guint prop_id,
                                  GValue *value, GParamSpec *pspec)
{
    PodOctoprintModule *self = POD_OCTOPRINT_MODULE(object);
    switch (prop_id)
    {
    case PROP_BASE_URL:
        g_value_set_string(value, self->base_url != NULL ? self->base_url : "");
        break;
    case PROP_API_KEY:
        g_value_set_string(value, self->api_key != NULL ? self->api_key : "");
        break;
    case PROP_POLL_SECONDS:
        g_value_set_uint(value, self->poll_seconds);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_octoprint_module_set_property(GObject *object, guint prop_id,
                                  const GValue *value, GParamSpec *pspec)
{
    PodOctoprintModule *self = POD_OCTOPRINT_MODULE(object);
    switch (prop_id)
    {
    case PROP_BASE_URL:
        g_free(self->base_url);
        self->base_url = g_strdup(g_value_get_string(value));
        break;
    case PROP_API_KEY:
        g_free(self->api_key);
        self->api_key = g_strdup(g_value_get_string(value));
        break;
    case PROP_POLL_SECONDS:
        self->poll_seconds = g_value_get_uint(value);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_octoprint_module_dispose(GObject *object)
{
    PodOctoprintModule *self = POD_OCTOPRINT_MODULE(object);
    if (self->monitoring)
    {
        PodEventSourceInterface *iface =
            POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(self));
        if (iface->stop != NULL)
            iface->stop(POD_EVENT_SOURCE(self));
    }
    g_clear_object(&self->session);
    g_clear_pointer(&self->base_url,       g_free);
    g_clear_pointer(&self->api_key,        g_free);
    g_clear_pointer(&self->cur.state,      g_free);
    g_clear_pointer(&self->cur.job_name,   g_free);
    G_OBJECT_CLASS(pod_octoprint_module_parent_class)->dispose(object);
}

static void
pod_octoprint_module_class_init(PodOctoprintModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->get_property = pod_octoprint_module_get_property;
    object_class->set_property = pod_octoprint_module_set_property;
    object_class->dispose      = pod_octoprint_module_dispose;

    module_class->get_name              = pod_octoprint_module_get_name;
    module_class->get_description       = pod_octoprint_module_get_description;
    module_class->get_config_example    = pod_octoprint_module_get_config_example;
    module_class->get_help              = pod_octoprint_module_get_help;
    module_class->activate              = pod_octoprint_module_activate;
    module_class->deactivate            = pod_octoprint_module_deactivate;
    module_class->configure             = pod_octoprint_module_configure;
    module_class->create_instance       = pod_octoprint_module_create_instance;
    module_class->get_constructor_params =
        pod_octoprint_module_get_constructor_params;

    octoprint_properties[PROP_BASE_URL] =
        g_param_spec_string("base-url", "Base URL",
                            "OctoPrint base URL (e.g. http://octopi.local)",
                            "",
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY |
                            G_PARAM_STATIC_STRINGS);
    octoprint_properties[PROP_API_KEY] =
        g_param_spec_string("api-key", "API Key",
                            "OctoPrint API key",
                            "",
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY |
                            G_PARAM_STATIC_STRINGS);
    octoprint_properties[PROP_POLL_SECONDS] =
        g_param_spec_uint("poll-seconds", "Poll seconds",
                          "Poll cadence (seconds)",
                          1, G_MAXUINT, OCTOPRINT_DEFAULT_POLL_SECONDS,
                          G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY |
                          G_PARAM_STATIC_STRINGS);

    g_object_class_install_properties(object_class, N_OCTOPRINT_PROPERTIES,
                                      octoprint_properties);
}

static void
pod_octoprint_module_init(PodOctoprintModule *self)
{
    self->base_url     = NULL;
    self->api_key      = NULL;
    self->poll_seconds = OCTOPRINT_DEFAULT_POLL_SECONDS;
    self->monitoring   = FALSE;
    self->context      = NULL;
    self->session      = NULL;
    self->poll_source  = NULL;
    self->have_state   = FALSE;
    self->cur.state      = NULL;
    self->cur.job_name   = NULL;
    self->cur.completion = 0.0;
    self->cur.time_left  = -1;
}

/*
 * Stamps this .so with the module ABI it was compiled against, so an
 * engine loading a stale copy of it can refuse rather than register a
 * GType whose class struct is a different shape.
 */
POD_MODULE_DECLARE_ABI()

G_MODULE_EXPORT GType
pod_module_register(void)
{
    return POD_TYPE_OCTOPRINT_MODULE;
}
