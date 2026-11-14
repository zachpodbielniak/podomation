/*
 * pod-caldav-module.c - GObject boilerplate, properties, registration
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>
#include <core/pod-http.h>
#include <string.h>

#include "pod-caldav-private.h"

/* --- Properties --- */

enum
{
    PROP_0,
    PROP_SERVER_URL,
    PROP_USERNAME,
    PROP_PASSWORD,
    PROP_CALENDAR_PATH,
    PROP_POLL_INTERVAL,
    PROP_LOOKAHEAD_MINUTES,
    N_PROPS
};

static GParamSpec *props[N_PROPS];

/* --- GObject type definition --- */

G_DEFINE_FINAL_TYPE_WITH_CODE(
    PodCaldavModule, pod_caldav_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE,
                          pod_caldav_module_event_source_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          pod_caldav_module_event_handler_init))

/* --- Shared helpers --- */

gchar *
caldav_build_url(PodCaldavModule *self,
                 const gchar     *suffix)
{
    const gchar *base;
    const gchar *path;
    gsize        base_len;
    gsize        path_len;
    gboolean     base_slash;
    gboolean     path_slash;

    base = self->server_url;
    path = self->calendar_path;

    if (base == NULL)
        return NULL;

    base_len   = strlen(base);
    base_slash = (base_len > 0 && base[base_len - 1] == '/');

    if (path == NULL || path[0] == '\0')
    {
        if (suffix == NULL || suffix[0] == '\0')
            return g_strdup(base);
        if (base_slash)
            return g_strdup_printf("%s%s", base, suffix);
        return g_strdup_printf("%s/%s", base, suffix);
    }

    path_len   = strlen(path);
    path_slash = (path_len > 0 && path[path_len - 1] == '/');

    if (suffix == NULL || suffix[0] == '\0')
    {
        if (base_slash)
            return g_strdup_printf("%s%s", base,
                                   (path[0] == '/') ? path + 1 : path);
        return g_strdup_printf("%s/%s", base,
                               (path[0] == '/') ? path + 1 : path);
    }

    if (base_slash)
    {
        return g_strdup_printf("%s%s%s%s",
                               base,
                               (path[0] == '/') ? path + 1 : path,
                               path_slash ? "" : "/",
                               suffix);
    }

    return g_strdup_printf("%s/%s%s%s",
                           base,
                           (path[0] == '/') ? path + 1 : path,
                           path_slash ? "" : "/",
                           suffix);
}

gboolean
caldav_http_request(PodCaldavModule  *self,
                    const gchar      *method,
                    const gchar      *url,
                    const gchar      *content_type,
                    const gchar      *body,
                    gchar           **response_body,
                    guint            *out_status,
                    GError          **error)
{
    SoupMessage        *msg;
    SoupMessageHeaders *headers;
    GBytes             *response;
    guint               status;
    gchar              *auth_str;
    gchar              *b64;
    gchar              *auth_header;

    if (self->session == NULL)
        self->session = soup_session_new();

    msg = pod_http_message_new(method, url, POD_HTTP_CARRIES_CREDENTIALS);
    if (msg == NULL)
    {
        g_set_error(error, POD_ERROR, POD_ERROR_NETWORK,
                    "caldav: invalid URL: %s", url);
        return FALSE;
    }

    headers = soup_message_get_request_headers(msg);

    /* Basic auth */
    if (self->username != NULL && self->password != NULL)
    {
        auth_str    = g_strdup_printf("%s:%s", self->username, self->password);
        b64         = g_base64_encode((const guchar *)auth_str, strlen(auth_str));
        auth_header = g_strdup_printf("Basic %s", b64);
        soup_message_headers_append(headers, "Authorization", auth_header);
        g_free(auth_str);
        g_free(b64);
        g_free(auth_header);
    }

    /* Request body */
    if (body != NULL && body[0] != '\0')
    {
        GBytes *body_bytes;

        body_bytes = g_bytes_new(body, strlen(body));
        soup_message_set_request_body_from_bytes(
            msg,
            (content_type != NULL) ? content_type : "application/xml; charset=utf-8",
            body_bytes);
        g_bytes_unref(body_bytes);
    }

    response = pod_http_send_and_read(self->session, msg, NULL, error);

    if (response == NULL)
    {
        g_object_unref(msg);
        return FALSE;
    }

    status = soup_message_get_status(msg);

    if (out_status != NULL)
        *out_status = status;

    if (status < 200 || status >= 300)
    {
        const gchar *resp_text;
        gsize        resp_len;

        resp_text = g_bytes_get_data(response, &resp_len);
        g_set_error(error, POD_ERROR, POD_ERROR_NETWORK,
                    "CalDAV server returned HTTP %u: %.*s",
                    status, (int)resp_len, resp_text);
        g_bytes_unref(response);
        g_object_unref(msg);
        return FALSE;
    }

    if (response_body != NULL)
    {
        const gchar *data;
        gsize        data_len;

        data         = g_bytes_get_data(response, &data_len);
        *response_body = g_strndup(data, data_len);
    }

    g_bytes_unref(response);
    g_object_unref(msg);
    return TRUE;
}

/* --- PodModule virtual methods --- */

static const gchar *
pod_caldav_module_get_name(PodModule *module)
{
    (void)module;
    return "caldav";
}

static const gchar *
pod_caldav_module_get_description(PodModule *module)
{
    (void)module;
    return "CalDAV calendar event source and handler via HTTP/iCal";
}

static const gchar *
pod_caldav_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  caldav:\n"
        "    enabled: true\n"
        "    server_url: \"https://caldav.example.com\"\n"
        "    username: \"\"\n"
        "    password: \"\"\n"
        "    calendar_path: \"/dav/calendars/user/calendar/\"\n"
        "    poll_interval_seconds: 60\n"
        "    lookahead_minutes: 15\n";
}

static const gchar *
pod_caldav_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  caldav:\n"
        "    enabled: true\n"
        "    server_url: \"https://caldav.example.com\"  # CalDAV server base URL\n"
        "    username: \"user\"                           # HTTP Basic auth username\n"
        "    password: \"secret\"                         # HTTP Basic auth password\n"
        "    calendar_path: \"/dav/calendars/user/cal/\"  # Path to calendar collection\n"
        "    poll_interval_seconds: 60                   # How often to poll (seconds)\n"
        "    lookahead_minutes: 15                       # Fire on_event_starting N min early\n"
        "\n"
        "  DSL:\n"
        "    caldav->config(server_url: \"https://caldav.example.com\", username: \"user\", password: \"secret\");\n"
        "    caldav->config_from_file(\"/etc/podomation/caldav.yaml\");\n"
        "\n"
        "  Works with any CalDAV-compliant server: Nextcloud, Radicale, Baikal,\n"
        "  Apple Calendar Server, Google Calendar (via CalDAV), etc.\n"
        "\n"
        "CONSTRUCTOR\n"
        "  new([server_url[, calendar_path[, username[, password]]]])\n"
        "    server_url (string): CalDAV server for THIS pod\n"
        "    calendar_path (string): calendar path on that server\n"
        "    username / password (string): credentials\n"
        "\n"
        "  One pod per target -- each connects to its own:\n"
        "    pod work = caldav->new(\"https://dav.work.example.com\", \"/cal/work\");\n"
        "    pod home = caldav->new(\"https://dav.home.example.com\", \"/cal/home\");\n"
        "\n"
        "  Every argument is optional and falls back to the module-level\n"
        "  caldav: config, so an existing setup that configures everything\n"
        "  in YAML and writes caldav->new() keeps working unchanged.\n"
        "\n"
        "EVENTS (source)\n"
        "  on_event_starting  Event starts within lookahead_minutes\n"
        "    Data: uid, summary, description, location, dtstart (ISO 8601),\n"
        "          dtend (ISO 8601), organizer, minutes_until (int64)\n"
        "\n"
        "  on_event_started   Event start time just passed (within poll interval)\n"
        "    Data: uid, summary, description, location, dtstart, dtend\n"
        "\n"
        "  on_event_ending    Event ends within next poll interval\n"
        "    Data: uid, summary, dtend\n"
        "\n"
        "  on_all_day_event   All-day event for today\n"
        "    Data: uid, summary, description, location, date (YYYY-MM-DD)\n"
        "\n"
        "  on_new_event       New event added to calendar (not previously seen)\n"
        "    Data: uid, summary, dtstart, dtend\n"
        "\n"
        "HANDLERS\n"
        "  create_event  Create a new calendar event via CalDAV PUT\n"
        "    Params: summary (required), dtstart (required), dtend (required),\n"
        "            description (optional), location (optional), uid (optional)\n"
        "\n"
        "  delete_event  Delete an event by UID via CalDAV DELETE\n"
        "    Params: uid (required)\n"
        "\n"
        "  update_event  Update fields on an existing event\n"
        "    Params: uid (required), summary, description, location (all optional)\n"
        "\n"
        "  list_events   List upcoming events\n"
        "    Params: days_ahead (int64, default 7)\n"
        "    Returns: {success, response (JSON array of event summaries)}\n"
        "\n"
        "EXAMPLES\n"
        "  # Announce upcoming meetings 15 minutes early\n"
        "  pod cal = caldav->new();\n"
        "  cal->on_event_starting\n"
        "    => gotify->send_message(\"{event->summary} starts in {event->minutes_until} min\");\n"
        "\n"
        "  # Create a reminder event when a deployment succeeds\n"
        "  pod ci = gitlab->new();\n"
        "  ci->on_pipeline_success\n"
        "    => caldav->create_event(\"Post-deploy check\", dtstart: ..., dtend: ...);\n"
        "\n"
        "NOTES\n"
        "  - Recurring events (RRULE) are stored raw; individual occurrences within\n"
        "    the poll window are detected normally from DTSTART/DTEND.\n"
        "  - Duplicate event firing is suppressed via an internal uid+dtstart table.\n"
        "  - All-day events fire once per day on the calendar date.\n";
}

static gboolean
pod_caldav_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_caldav_module_deactivate(PodModule *module)
{
    PodCaldavModule *self = POD_CALDAV_MODULE(module);

    if (self->running)
        pod_event_source_stop(POD_EVENT_SOURCE(self));
}

static void
pod_caldav_module_configure_impl(PodModule *module,
                                 gpointer   config)
{
    PodCaldavModule *self;
    PodConfig       *cfg;

    if (config == NULL)
        return;

    self = POD_CALDAV_MODULE(module);
    cfg  = POD_CONFIG(config);

    if (cfg->modules.caldav.server_url != NULL)
    {
        g_free(self->server_url);
        self->server_url = g_strdup(cfg->modules.caldav.server_url);
    }

    if (cfg->modules.caldav.username != NULL)
    {
        g_free(self->username);
        self->username = g_strdup(cfg->modules.caldav.username);
    }

    if (cfg->modules.caldav.password != NULL)
    {
        g_free(self->password);
        self->password = g_strdup(cfg->modules.caldav.password);
    }

    if (cfg->modules.caldav.calendar_path != NULL)
    {
        g_free(self->calendar_path);
        self->calendar_path = g_strdup(cfg->modules.caldav.calendar_path);
    }

    if (cfg->modules.caldav.poll_interval_seconds > 0)
        self->poll_interval_seconds = cfg->modules.caldav.poll_interval_seconds;

    if (cfg->modules.caldav.lookahead_minutes > 0)
        self->lookahead_minutes = cfg->modules.caldav.lookahead_minutes;
}

/* --- GObject lifecycle --- */

static void
pod_caldav_module_get_property(GObject    *object,
                               guint       prop_id,
                               GValue     *value,
                               GParamSpec *pspec)
{
    PodCaldavModule *self = POD_CALDAV_MODULE(object);

    switch (prop_id)
    {
    case PROP_SERVER_URL:
        g_value_set_string(value, self->server_url);
        break;
    case PROP_USERNAME:
        g_value_set_string(value, self->username);
        break;
    case PROP_PASSWORD:
        g_value_set_string(value, self->password);
        break;
    case PROP_CALENDAR_PATH:
        g_value_set_string(value, self->calendar_path);
        break;
    case PROP_POLL_INTERVAL:
        g_value_set_uint(value, self->poll_interval_seconds);
        break;
    case PROP_LOOKAHEAD_MINUTES:
        g_value_set_uint(value, self->lookahead_minutes);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_caldav_module_set_property(GObject      *object,
                               guint         prop_id,
                               const GValue *value,
                               GParamSpec   *pspec)
{
    PodCaldavModule *self = POD_CALDAV_MODULE(object);

    switch (prop_id)
    {
    case PROP_SERVER_URL:
        g_free(self->server_url);
        self->server_url = g_value_dup_string(value);
        break;
    case PROP_USERNAME:
        g_free(self->username);
        self->username = g_value_dup_string(value);
        break;
    case PROP_PASSWORD:
        g_free(self->password);
        self->password = g_value_dup_string(value);
        break;
    case PROP_CALENDAR_PATH:
        g_free(self->calendar_path);
        self->calendar_path = g_value_dup_string(value);
        break;
    case PROP_POLL_INTERVAL:
        self->poll_interval_seconds = g_value_get_uint(value);
        break;
    case PROP_LOOKAHEAD_MINUTES:
        self->lookahead_minutes = g_value_get_uint(value);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_caldav_module_dispose(GObject *object)
{
    PodCaldavModule *self = POD_CALDAV_MODULE(object);

    pod_source_clear(&self->poll_source);

    g_clear_object(&self->session);

    if (self->fired_events != NULL)
    {
        g_hash_table_destroy(self->fired_events);
        self->fired_events = NULL;
    }

    G_OBJECT_CLASS(pod_caldav_module_parent_class)->dispose(object);
}

static void
pod_caldav_module_finalize(GObject *object)
{
    PodCaldavModule *self = POD_CALDAV_MODULE(object);

    g_free(self->server_url);
    g_free(self->username);
    g_free(self->password);
    g_free(self->calendar_path);

    G_OBJECT_CLASS(pod_caldav_module_parent_class)->finalize(object);
}

/* --- Class and instance init --- */

/* --- Constructor instance creation --- */

/*
 * Per-pod connection settings.
 *
 * Every parameter is optional and falls back to the module-level
 * `caldav:` config, so an existing configuration that sets everything in
 * YAML and writes caldav->new() keeps working unchanged. Naming a target
 * here is what lets one engine talk to more than one.
 */
static const PodConstructorParamInfo caldav_constructor_params[] = {
    {
        "server_url",
        "string",
        "CalDAV server URL for THIS pod. Defaults to the module-level caldav: config.",
        FALSE
    },
    {
        "calendar_path",
        "string",
        "Calendar path on that server. Defaults to the module-level caldav: config.",
        FALSE
    },
    {
        "username",
        "string",
        "CalDAV username. Defaults to the module-level caldav: config.",
        FALSE
    },
    {
        "password",
        "string",
        "CalDAV password. Defaults to the module-level caldav: config.",
        FALSE
    }
};

static const PodConstructorParamInfo *
pod_caldav_module_get_constructor_params(PodModule *self, guint *n_params)
{
    (void)self;
    *n_params = G_N_ELEMENTS(caldav_constructor_params);
    return caldav_constructor_params;
}

/* Unset optional arguments arrive as empty strings when the engine pads
 * a kwargs call, so treat "" as absent. */
static const gchar *
ctor_arg(GPtrArray *args, guint index)
{
    const gchar *value;

    if (args == NULL || index >= args->len)
        return NULL;

    value = g_ptr_array_index(args, index);
    if (value == NULL || value[0] == '\0')
        return NULL;

    return value;
}

/*
 * Without this the base class default discarded the constructor
 * arguments, so every pod shared the single target named in the
 * module-level config -- one server for the whole runtime.
 */
static PodModule *
pod_caldav_module_create_instance(PodModule   *self,
                                 const gchar *constructor_name,
                                 GPtrArray   *constructor_args)
{
    PodCaldavModule *instance;
    const gchar *arg;

    (void)constructor_name;

    instance = pod_caldav_module_new();

    /* YAML config first, constructor arguments on top. */
    pod_module_inherit_config(POD_MODULE(instance), self);

    arg = ctor_arg(constructor_args, 0);
    if (arg != NULL)
        g_object_set(instance, "server-url", arg, NULL);
    arg = ctor_arg(constructor_args, 1);
    if (arg != NULL)
        g_object_set(instance, "calendar-path", arg, NULL);
    arg = ctor_arg(constructor_args, 2);
    if (arg != NULL)
        g_object_set(instance, "username", arg, NULL);
    arg = ctor_arg(constructor_args, 3);
    if (arg != NULL)
        g_object_set(instance, "password", arg, NULL);
    return POD_MODULE(instance);
}

static void
pod_caldav_module_class_init(PodCaldavModuleClass *klass)
{
    GObjectClass   *obj_class = G_OBJECT_CLASS(klass);
    PodModuleClass *mod_class = POD_MODULE_CLASS(klass);

    obj_class->get_property = pod_caldav_module_get_property;
    obj_class->set_property = pod_caldav_module_set_property;
    obj_class->dispose      = pod_caldav_module_dispose;
    obj_class->finalize     = pod_caldav_module_finalize;

    mod_class->get_name           = pod_caldav_module_get_name;
    mod_class->get_description    = pod_caldav_module_get_description;
    mod_class->get_config_example = pod_caldav_module_get_config_example;
    mod_class->get_help           = pod_caldav_module_get_help;
    mod_class->activate           = pod_caldav_module_activate;
    mod_class->deactivate         = pod_caldav_module_deactivate;
    mod_class->configure          = pod_caldav_module_configure_impl;
    mod_class->create_instance = pod_caldav_module_create_instance;
    mod_class->get_constructor_params =
        pod_caldav_module_get_constructor_params;

    props[PROP_SERVER_URL] =
        g_param_spec_string("server-url", "Server URL",
                            "CalDAV server base URL",
                            "https://caldav.example.com",
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_USERNAME] =
        g_param_spec_string("username", "Username",
                            "HTTP Basic auth username",
                            NULL,
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_PASSWORD] =
        g_param_spec_string("password", "Password",
                            "HTTP Basic auth password",
                            NULL,
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_CALENDAR_PATH] =
        g_param_spec_string("calendar-path", "Calendar Path",
                            "Path to the calendar collection",
                            "/dav/calendars/user/calendar/",
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_POLL_INTERVAL] =
        g_param_spec_uint("poll-interval-seconds", "Poll Interval",
                          "How often to poll the CalDAV server (seconds)",
                          5, 86400, 60,
                          G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_LOOKAHEAD_MINUTES] =
        g_param_spec_uint("lookahead-minutes", "Lookahead Minutes",
                          "Minutes before event start to fire on_event_starting",
                          1, 1440, 15,
                          G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    g_object_class_install_properties(obj_class, N_PROPS, props);
}

static void
pod_caldav_module_init(PodCaldavModule *self)
{
    self->server_url            = g_strdup("https://caldav.example.com");
    self->username              = NULL;
    self->password              = NULL;
    self->calendar_path         = g_strdup("/dav/calendars/user/calendar/");
    self->poll_interval_seconds = 60;
    self->lookahead_minutes     = 15;
    self->session               = NULL;
    self->poll_source         = NULL;
    self->running               = FALSE;
    self->last_sync_token       = 0;
    self->fired_events          = g_hash_table_new_full(
                                      g_str_hash, g_str_equal,
                                      g_free, NULL);
}

/* --- Public API --- */

PodCaldavModule *
pod_caldav_module_new(void)
{
    return g_object_new(POD_TYPE_CALDAV_MODULE, NULL);
}

/* --- Module entry point --- */

/*
 * Stamps this .so with the module ABI it was compiled against, so an
 * engine loading a stale copy of it can refuse rather than register a
 * GType whose class struct is a different shape.
 */
POD_MODULE_DECLARE_ABI()

G_MODULE_EXPORT GType
pod_module_register(void)
{
    return POD_TYPE_CALDAV_MODULE;
}
