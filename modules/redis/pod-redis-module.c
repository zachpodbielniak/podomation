/*
 * pod-redis-module.c - GObject boilerplate, properties, registration
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 */

#include <podomation.h>
#include <string.h>

#include "pod-redis-private.h"

/* --- Properties --- */

enum
{
    PROP_0,
    PROP_HOST,
    PROP_PORT,
    PROP_PASSWORD,
    PROP_DB_INDEX,
    PROP_USE_TLS,
    PROP_CONNECT_TIMEOUT_MS,
    N_PROPS
};

static GParamSpec *props[N_PROPS];

/* --- GObject type definition --- */

G_DEFINE_FINAL_TYPE_WITH_CODE(
    PodRedisModule, pod_redis_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE,
                          pod_redis_module_event_source_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          pod_redis_module_event_handler_init))

/* --- PodModule virtual methods --- */

static const gchar *
pod_redis_module_get_name(PodModule *module)
{
    (void)module;
    return "redis";
}

static const gchar *
pod_redis_module_get_description(PodModule *module)
{
    (void)module;
    return "Redis Pub/Sub event source and command handler via RESP protocol";
}

static const gchar *
pod_redis_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  redis:\n"
        "    enabled: true\n"
        "    host: \"127.0.0.1\"\n"
        "    port: 6379\n"
        "    password: \"\"          # optional AUTH password\n"
        "    db_index: 0            # SELECT database index\n"
        "    use_tls: false\n"
        "    connect_timeout_ms: 5000\n";
}

static const gchar *
pod_redis_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  redis:\n"
        "    enabled: true\n"
        "    host: \"127.0.0.1\"       # Redis server hostname or IP\n"
        "    port: 6379               # Redis server port\n"
        "    password: \"\"            # AUTH password (empty = no auth)\n"
        "    db_index: 0              # Database index for SELECT\n"
        "    use_tls: false           # Connect via TLS, certificate checked\n"
        "    connect_timeout_ms: 5000 # Connection timeout in milliseconds\n"
        "\n"
        "  DSL:\n"
        "    redis->config(host: \"127.0.0.1\", port: 6379, password: \"secret\");\n"
        "    redis->config_from_file(\"/etc/podomation/redis.yaml\");\n"
        "\n"
        "  Uses RESP protocol directly; no hiredis dependency.\n"
        "  The subscribe source uses a dedicated persistent connection.\n"
        "  Command handlers use fresh connections per call.\n"
        "\n"
        "CONSTRUCTOR\n"
        "  new([host[, port[, password[, db_index]]]])\n"
        "    host (string): Redis host for THIS pod\n"
        "    port (integer): Redis port\n"
        "    password (string): auth password\n"
        "    db_index (integer): database index\n"
        "\n"
        "  One pod per target -- each connects to its own:\n"
        "    pod cache = redis->new(\"cache.example.com\", 6379);\n"
        "    pod queue = redis->new(host: \"queue.example.com\", port: 6380);\n"
        "\n"
        "  Every argument is optional and falls back to the module-level\n"
        "  redis: config, so an existing setup that configures everything\n"
        "  in YAML and writes redis->new() keeps working unchanged.\n"
        "\n"
        "EVENTS (source)\n"
        "  on_message         Message received on a subscribed channel\n"
        "    Data: channel (string), message (string), pattern (string, psubscribe only)\n"
        "\n"
        "  on_subscribe_ok    Successfully subscribed to a channel\n"
        "    Data: channel (string), subscription_count (int64)\n"
        "\n"
        "  on_error           Connection or subscribe error\n"
        "    Data: error (string)\n"
        "    on_error is a word of the DSL: write r->/on_error/ => ...\n"
        "\n"
        "  on_disconnected    The subscriptions are gone; follows on_error\n"
        "    Data: error (string)\n"
        "\n"
        "HANDLERS\n"
        "  subscribe          Subscribe to channel(s) for events\n"
        "    Params: channels (string, comma-separated)\n"
        "\n"
        "  psubscribe         Pattern subscribe (glob patterns)\n"
        "    Params: patterns (string, comma-separated)\n"
        "\n"
        "  publish            Publish a message to a channel\n"
        "    Params: channel (string), message (string)\n"
        "\n"
        "  set                SET key value\n"
        "    Params: key (string), value (string), expire_seconds (int64, optional)\n"
        "\n"
        "  get                GET key\n"
        "    Params: key (string)\n"
        "    Returns: {success, value (string or absent if nil)}\n"
        "\n"
        "  del                DEL one or more keys\n"
        "    Params: keys (string, comma-separated)\n"
        "\n"
        "  expire             EXPIRE key seconds\n"
        "    Params: key (string), seconds (int64)\n"
        "\n"
        "  lpush              LPUSH list value\n"
        "    Params: key (string), value (string)\n"
        "\n"
        "  rpush              RPUSH list value\n"
        "    Params: key (string), value (string)\n"
        "\n"
        "  lrange             LRANGE list start stop\n"
        "    Params: key (string), start (int64, default 0), stop (int64, default -1)\n"
        "    Returns: {success, response}\n"
        "\n"
        "  hset               HSET hash field value\n"
        "    Params: key (string), field (string), value (string)\n"
        "\n"
        "  hget               HGET hash field\n"
        "    Params: key (string), field (string)\n"
        "    Returns: {success, value (string or absent if nil)}\n"
        "\n"
        "  hdel               HDEL hash field\n"
        "    Params: key (string), field (string)\n"
        "\n"
        "  incr               INCR key\n"
        "    Params: key (string)\n"
        "    Returns: {success, value (int64)}\n"
        "\n"
        "  keys               KEYS pattern\n"
        "    Params: pattern (string)\n"
        "    Returns: {success, response}\n"
        "\n"
        "EXAMPLES\n"
        "  # Subscribe and log all messages on a channel\n"
        "  pod r = redis->new();\n"
        "  r->subscribe(\"channels: news\");\n"
        "  r->on_message => log->write_info(\"{event->channel}: {event->message}\");\n"
        "\n"
        "  # Set a key with TTL\n"
        "  r->set(\"key: session:abc\", \"value: active\", \"expire_seconds: 3600\");\n"
        "\n"
        "NOTES\n"
        "  - Subscribe source runs a background thread for blocking receive.\n"
        "  - Signal emissions are marshalled back to the main GMainContext.\n"
        "  - Patterns use Redis glob syntax: *, ?, [abc].\n"
        "  - use_tls: the certificate has to be valid for host and signed\n"
        "    by an authority the system trusts; add your own CA to the\n"
        "    system's. If the handshake fails nothing is sent, the password\n"
        "    included, and there is no fall back to a plain connection.\n"
        "  - A reply over 64 MB, a line over 64 KB or lists nested over 16\n"
        "    deep end the connection with an error.\n"
        "  - connect_timeout_ms is for connecting and for what is sent. A\n"
        "    subscription may be quiet for any length of time.\n"
        "  - A lost subscription raises on_error and on_disconnected once\n"
        "    and is not opened again; the pod has to be started again.\n";
}

static gboolean
pod_redis_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_redis_module_deactivate(PodModule *module)
{
    PodRedisModule *self = POD_REDIS_MODULE(module);

    if (self->running)
        pod_event_source_stop(POD_EVENT_SOURCE(self));
}

static void
pod_redis_module_configure_impl(PodModule *module,
                                gpointer   config)
{
    PodRedisModule *self;
    PodConfig      *cfg;

    if (config == NULL)
        return;

    self = POD_REDIS_MODULE(module);
    cfg  = POD_CONFIG(config);

    if (cfg->modules.redis.host != NULL)
    {
        g_free(self->host);
        self->host = g_strdup(cfg->modules.redis.host);
    }

    if (cfg->modules.redis.password != NULL)
    {
        g_free(self->password);
        self->password = g_strdup(cfg->modules.redis.password);
    }

    self->port               = cfg->modules.redis.port;
    self->db_index           = cfg->modules.redis.db_index;
    self->use_tls            = cfg->modules.redis.use_tls;
    self->connect_timeout_ms = cfg->modules.redis.connect_timeout_ms;
}

/* --- GObject lifecycle --- */

static void
pod_redis_module_get_property(GObject    *object,
                              guint       prop_id,
                              GValue     *value,
                              GParamSpec *pspec)
{
    PodRedisModule *self = POD_REDIS_MODULE(object);

    switch (prop_id)
    {
    case PROP_HOST:
        g_value_set_string(value, self->host);
        break;
    case PROP_PORT:
        g_value_set_uint(value, self->port);
        break;
    case PROP_PASSWORD:
        g_value_set_string(value, self->password);
        break;
    case PROP_DB_INDEX:
        g_value_set_uint(value, self->db_index);
        break;
    case PROP_USE_TLS:
        g_value_set_boolean(value, self->use_tls);
        break;
    case PROP_CONNECT_TIMEOUT_MS:
        g_value_set_uint(value, self->connect_timeout_ms);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_redis_module_set_property(GObject      *object,
                              guint         prop_id,
                              const GValue *value,
                              GParamSpec   *pspec)
{
    PodRedisModule *self = POD_REDIS_MODULE(object);

    switch (prop_id)
    {
    case PROP_HOST:
        g_free(self->host);
        self->host = g_value_dup_string(value);
        break;
    case PROP_PORT:
        self->port = g_value_get_uint(value);
        break;
    case PROP_PASSWORD:
        g_free(self->password);
        self->password = g_value_dup_string(value);
        break;
    case PROP_DB_INDEX:
        self->db_index = g_value_get_uint(value);
        break;
    case PROP_USE_TLS:
        self->use_tls = g_value_get_boolean(value);
        break;
    case PROP_CONNECT_TIMEOUT_MS:
        self->connect_timeout_ms = g_value_get_uint(value);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_redis_module_dispose(GObject *object)
{
    PodRedisModule *self = POD_REDIS_MODULE(object);

    if (self->running)
        pod_event_source_stop(POD_EVENT_SOURCE(self));

    if (self->main_context != NULL)
    {
        g_main_context_unref(self->main_context);
        self->main_context = NULL;
    }

    G_OBJECT_CLASS(pod_redis_module_parent_class)->dispose(object);
}

static void
pod_redis_module_finalize(GObject *object)
{
    PodRedisModule *self = POD_REDIS_MODULE(object);

    g_free(self->host);
    g_free(self->password);

    g_list_free_full(self->subscribed_channels, g_free);
    g_list_free_full(self->subscribed_patterns, g_free);

    g_mutex_clear(&self->sub_mutex);

    G_OBJECT_CLASS(pod_redis_module_parent_class)->finalize(object);
}

/* --- Class and instance init --- */

/* --- Constructor instance creation --- */

/*
 * Per-pod connection settings.
 *
 * Every parameter is optional and falls back to the module-level
 * `redis:` config, so an existing configuration that sets everything in
 * YAML and writes redis->new() keeps working unchanged. Naming a target
 * here is what lets one engine talk to more than one.
 */
static const PodConstructorParamInfo redis_constructor_params[] = {
    {
        "host",
        "string",
        "Redis host for THIS pod. Defaults to the module-level redis: config.",
        FALSE
    },
    {
        "port",
        "integer",
        "Redis port. Defaults to the module-level redis: config.",
        FALSE
    },
    {
        "password",
        "string",
        "Redis password. Defaults to the module-level redis: config.",
        FALSE
    },
    {
        "db_index",
        "integer",
        "Redis database index. Defaults to the module-level redis: config.",
        FALSE
    }
};

static const PodConstructorParamInfo *
pod_redis_module_get_constructor_params(PodModule *self, guint *n_params)
{
    (void)self;
    *n_params = G_N_ELEMENTS(redis_constructor_params);
    return redis_constructor_params;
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
pod_redis_module_create_instance(PodModule   *self,
                                 const gchar *constructor_name,
                                 GPtrArray   *constructor_args)
{
    PodRedisModule *instance;
    const gchar *arg;

    (void)constructor_name;

    instance = pod_redis_module_new();

    /* YAML config first, constructor arguments on top. */
    pod_module_inherit_config(POD_MODULE(instance), self);

    arg = ctor_arg(constructor_args, 0);
    if (arg != NULL)
        g_object_set(instance, "host", arg, NULL);
    arg = ctor_arg(constructor_args, 1);
    if (arg != NULL)
    {
        guint64 parsed = g_ascii_strtoull(arg, NULL, 10);

        if (parsed > 0 && parsed <= G_MAXUINT)
            g_object_set(instance, "port", (guint)parsed, NULL);
        else
            g_warning("redis: ignoring invalid port '%s'", arg);
    }
    arg = ctor_arg(constructor_args, 2);
    if (arg != NULL)
        g_object_set(instance, "password", arg, NULL);
    arg = ctor_arg(constructor_args, 3);
    if (arg != NULL)
    {
        guint64 parsed = g_ascii_strtoull(arg, NULL, 10);

        if (parsed > 0 && parsed <= G_MAXUINT)
            g_object_set(instance, "db-index", (guint)parsed, NULL);
        else
            g_warning("redis: ignoring invalid db_index '%s'", arg);
    }
    return POD_MODULE(instance);
}

static void
pod_redis_module_class_init(PodRedisModuleClass *klass)
{
    GObjectClass   *obj_class = G_OBJECT_CLASS(klass);
    PodModuleClass *mod_class = POD_MODULE_CLASS(klass);

    obj_class->get_property = pod_redis_module_get_property;
    obj_class->set_property = pod_redis_module_set_property;
    obj_class->dispose      = pod_redis_module_dispose;
    obj_class->finalize     = pod_redis_module_finalize;

    mod_class->get_name           = pod_redis_module_get_name;
    mod_class->get_description    = pod_redis_module_get_description;
    mod_class->get_config_example = pod_redis_module_get_config_example;
    mod_class->get_help           = pod_redis_module_get_help;
    mod_class->activate           = pod_redis_module_activate;
    mod_class->deactivate         = pod_redis_module_deactivate;
    mod_class->configure          = pod_redis_module_configure_impl;
    mod_class->create_instance = pod_redis_module_create_instance;
    mod_class->get_constructor_params =
        pod_redis_module_get_constructor_params;

    props[PROP_HOST] =
        g_param_spec_string("host", "Host",
                            "Redis server hostname or IP",
                            "127.0.0.1",
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_PORT] =
        g_param_spec_uint("port", "Port",
                          "Redis server port",
                          1, 65535, 6379,
                          G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_PASSWORD] =
        g_param_spec_string("password", "Password",
                            "Optional AUTH password",
                            NULL,
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_DB_INDEX] =
        g_param_spec_uint("db-index", "DB Index",
                          "Database index for SELECT",
                          0, 15, 0,
                          G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_USE_TLS] =
        g_param_spec_boolean("use-tls", "Use TLS",
                             "Connect via TLS",
                             FALSE,
                             G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    props[PROP_CONNECT_TIMEOUT_MS] =
        g_param_spec_uint("connect-timeout-ms", "Connect Timeout (ms)",
                          "Connection timeout in milliseconds",
                          0, G_MAXUINT, 5000,
                          G_PARAM_READWRITE | G_PARAM_CONSTRUCT);

    g_object_class_install_properties(obj_class, N_PROPS, props);
}

static void
pod_redis_module_init(PodRedisModule *self)
{
    self->host               = g_strdup("127.0.0.1");
    self->port               = 6379;
    self->password           = NULL;
    self->db_index           = 0;
    self->use_tls            = FALSE;
    self->connect_timeout_ms = 5000;
    self->sub_conn           = NULL;
    self->sub_cancel         = NULL;
    self->sub_thread         = NULL;
    self->running            = FALSE;
    self->subscribed_channels = NULL;
    self->subscribed_patterns = NULL;
    self->main_context        = NULL;
    g_mutex_init(&self->sub_mutex);
}

/* --- Public API --- */

PodRedisModule *
pod_redis_module_new(void)
{
    return g_object_new(POD_TYPE_REDIS_MODULE, NULL);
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
    return POD_TYPE_REDIS_MODULE;
}
