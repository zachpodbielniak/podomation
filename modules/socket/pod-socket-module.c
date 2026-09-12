/*
 * pod-socket-module.c - Socket module GObject boilerplate
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file contains only type registration, GObject overrides, and
 * PodModule overrides. The PodEventSource implementation is in
 * pod-socket-source.c and the PodEventHandler implementation is in
 * pod-socket-handler.c.
 */

#include <podomation.h>

#include "pod-socket-private.h"

G_DEFINE_FINAL_TYPE_WITH_CODE(PodSocketModule, pod_socket_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE, pod_socket_module_event_source_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER, pod_socket_module_event_handler_init))

enum
{
    PROP_0,
    PROP_ADDRESS,
    PROP_PORT,
    N_PROPERTIES
};

static GParamSpec *socket_properties[N_PROPERTIES] = { NULL };

/* --- PodModule overrides --- */

static const gchar *
pod_socket_module_get_name(PodModule *module)
{
    (void)module;
    return "socket";
}

static const gchar *
pod_socket_module_get_description(PodModule *module)
{
    (void)module;
    return "TCP/Unix socket event source and message handler";
}

static const gchar *
pod_socket_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  socket:\n"
        "    enabled: true\n"
        "    default_address: \"127.0.0.1\"\n"
        "    default_port: 0\n"
        "    socket_type: \"tcp\"\n";
}

static const gchar *
pod_socket_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  socket:\n"
        "    enabled: true\n"
        "    default_address: \"127.0.0.1\"   # Bind address\n"
        "    default_port: 0                # Port (0 = auto-assign)\n"
        "    socket_type: \"tcp\"             # \"tcp\" or \"udp\"\n"
        "\n"
        "  DSL:\n"
        "    socket->config(address: \"0.0.0.0\", port: 9000);\n"
        "    socket->config_from_file(\"/etc/podomation/socket.yaml\");\n"
        "\n"
        "CONSTRUCTOR\n"
        "  new([address[, port]])   Create a socket server event source\n"
        "    address (string, optional): Bind address. Default: \"0.0.0.0\"\n"
        "    port (integer, optional): Port to listen on. Default: from config\n"
        "\n"
        "EVENTS (source)\n"
        "  on_message        Data received from a client\n"
        "    Data: message (string), remote_address (string), remote_port (uint)\n"
        "\n"
        "  on_connect        Client connected\n"
        "    Data: remote_address (string), remote_port (uint)\n"
        "\n"
        "  on_disconnect     Client disconnected\n"
        "    Data: remote_address (string), remote_port (uint)\n"
        "\n"
        "HANDLERS\n"
        "  send              Send a message to connected clients\n"
        "    Params: message (string, required)\n"
        "\n"
        "EXAMPLES\n"
        "  # Simple TCP echo server\n"
        "  pod server = socket_event->new(\"0.0.0.0\", 9000);\n"
        "  server->on_message => socket_event->send(\"{message}\");\n"
        "\n"
        "  # Log all connections\n"
        "  server->on_connect => log->write_info(\"connected: {remote_address}\");\n"
        "  server->on_disconnect => log->write_info(\"disconnected: {remote_address}\");\n"
        "\n"
        "  # Forward socket data to MQTT\n"
        "  server->on_message\n"
        "    => mq_mqtt->publish(\"sensors/raw\", \"{message}\");\n"
        "\n"
        "NOTES\n"
        "  - Supports TCP socket connections via GSocketService.\n"
        "  - Constructor args override address and port:\n"
        "    socket_event->new(\"0.0.0.0\", 9000)\n"
        "  - Multiple clients can connect simultaneously.\n"
        "  - Messages are newline-delimited by default.\n";
}

static gboolean
pod_socket_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_socket_module_deactivate(PodModule *module)
{
    PodEventSourceInterface *iface = POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(module));
    if (iface->stop != NULL)
        iface->stop(POD_EVENT_SOURCE(module));
}

static void
pod_socket_module_configure_impl(PodModule *module,
                                 gpointer   config)
{
    PodSocketModule *self;
    PodConfig       *cfg;
    PodSocketConfig *sc;

    if (config == NULL)
        return;

    self = POD_SOCKET_MODULE(module);
    cfg  = POD_CONFIG(config);
    sc   = &cfg->modules.socket;

    if (sc->default_address != NULL)
    {
        g_free(self->address);
        self->address = g_strdup(sc->default_address);
    }

    if (sc->default_port > 0)
        self->port = sc->default_port;
}

static PodModule *
pod_socket_module_create_instance(PodModule   *self,
                                  const gchar *constructor_name,
                                  GPtrArray   *constructor_args)
{
    const gchar *address = "0.0.0.0";
    guint        port    = 0;

    (void)self;
    (void)constructor_name;

    if (constructor_args != NULL && constructor_args->len > 0)
    {
        address = g_ptr_array_index(constructor_args, 0);

        if (constructor_args->len > 1)
        {
            const gchar *arg = g_ptr_array_index(constructor_args, 1);
            guint64 val = g_ascii_strtoull(arg, NULL, 10);

            if (val <= 65535)
                port = (guint)val;
        }
    }

    return POD_MODULE(pod_socket_module_new(address, port));
}

/* --- Constructor parameter introspection --- */

static const PodConstructorParamInfo socket_constructor_params[] = {
    {
        "address",
        "string",
        "Bind address for the socket server. Default: \"0.0.0.0\".",
        FALSE  /* optional */
    },
    {
        "port",
        "integer",
        "Port to listen on. Default: from config (0 = auto-assign).",
        FALSE  /* optional */
    }
};

static const PodConstructorParamInfo *
pod_socket_module_get_constructor_params(PodModule *self, guint *n_params)
{
    (void)self;
    *n_params = G_N_ELEMENTS(socket_constructor_params);
    return socket_constructor_params;
}

/* --- GObject overrides --- */

static void
pod_socket_module_get_property(GObject    *object,
                               guint       prop_id,
                               GValue     *value,
                               GParamSpec *pspec)
{
    PodSocketModule *self = POD_SOCKET_MODULE(object);

    switch (prop_id)
    {
    case PROP_ADDRESS:
        g_value_set_string(value, self->address);
        break;
    case PROP_PORT:
        g_value_set_uint(value, self->port);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_socket_module_set_property(GObject      *object,
                               guint         prop_id,
                               const GValue *value,
                               GParamSpec   *pspec)
{
    PodSocketModule *self = POD_SOCKET_MODULE(object);

    switch (prop_id)
    {
    case PROP_ADDRESS:
        g_free(self->address);
        self->address = g_value_dup_string(value);
        break;
    case PROP_PORT:
        self->port = g_value_get_uint(value);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_socket_module_dispose(GObject *object)
{
    PodSocketModule *self = POD_SOCKET_MODULE(object);

    if (self->service != NULL)
    {
        if (self->listening)
        {
            g_socket_service_stop(self->service);
            self->listening = FALSE;
        }
        g_clear_object(&self->service);
    }

    /* Close all client connections */
    {
    GList *l;
    for (l = self->clients; l != NULL; l = l->next)
    {
        PodSocketClient *client = l->data;
        g_clear_object(&client->input);
        g_clear_object(&client->connection);
        g_free(client->remote_address);
        g_free(client);
    }
    }
    g_list_free(self->clients);
    self->clients = NULL;

    G_OBJECT_CLASS(pod_socket_module_parent_class)->dispose(object);
}

static void
pod_socket_module_finalize(GObject *object)
{
    PodSocketModule *self = POD_SOCKET_MODULE(object);

    g_free(self->address);

    G_OBJECT_CLASS(pod_socket_module_parent_class)->finalize(object);
}

/* --- Class and instance init --- */

static void
pod_socket_module_class_init(PodSocketModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->get_property = pod_socket_module_get_property;
    object_class->set_property = pod_socket_module_set_property;
    object_class->dispose      = pod_socket_module_dispose;
    object_class->finalize     = pod_socket_module_finalize;

    module_class->get_name        = pod_socket_module_get_name;
    module_class->get_description    = pod_socket_module_get_description;
    module_class->get_config_example = pod_socket_module_get_config_example;
    module_class->get_help           = pod_socket_module_get_help;
    module_class->activate           = pod_socket_module_activate;
    module_class->deactivate      = pod_socket_module_deactivate;
    module_class->configure       = pod_socket_module_configure_impl;
    module_class->create_instance        = pod_socket_module_create_instance;
    module_class->get_constructor_params = pod_socket_module_get_constructor_params;

    /**
     * PodSocketModule:address:
     *
     * The address to bind the socket server to.
     */
    socket_properties[PROP_ADDRESS] =
        g_param_spec_string("address",
                            "Address",
                            "Address to bind to",
                            "0.0.0.0",
                            G_PARAM_READWRITE |
                            G_PARAM_CONSTRUCT_ONLY |
                            G_PARAM_STATIC_STRINGS);

    /**
     * PodSocketModule:port:
     *
     * The TCP port the socket server listens on.
     */
    socket_properties[PROP_PORT] =
        g_param_spec_uint("port",
                          "Port",
                          "TCP port to listen on",
                          0, 65535, 0,
                          G_PARAM_READWRITE |
                          G_PARAM_CONSTRUCT_ONLY |
                          G_PARAM_STATIC_STRINGS);

    g_object_class_install_properties(object_class, N_PROPERTIES,
                                      socket_properties);
}

static void
pod_socket_module_init(PodSocketModule *self)
{
    self->address   = NULL;
    self->port      = 0;
    self->service   = NULL;
    self->clients   = NULL;
    self->listening = FALSE;
}

/* --- Public API --- */

PodSocketModule *
pod_socket_module_new(const gchar *address, guint port)
{
    return g_object_new(POD_TYPE_SOCKET_MODULE,
                        "address", address,
                        "port", port,
                        NULL);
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
    return POD_TYPE_SOCKET_MODULE;
}
