/*
 * pod-mqueue-module.c - POSIX mqueue message queue module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Concrete MQ module that uses POSIX message queues as the transport.
 * Overrides create_broker() to return a PodMqueueBroker, and
 * configure() to read PodMqueueConfig settings.
 */

#include <podomation.h>

#include "pod-mqueue-module.h"
#include "pod-mqueue-broker.h"

/**
 * SECTION:pod-mqueue-module
 * @title: PodMqueueModule
 * @short_description: POSIX mqueue message queue module
 *
 * #PodMqueueModule is the concrete MQ module backed by POSIX message
 * queues. It creates a #PodMqueueBroker and configures it with
 * settings from #PodMqueueConfig (queue prefix, message limits).
 */

struct _PodMqueueModule
{
    PodMqModule  parent_instance;

    gchar       *queue_prefix;
    guint        max_msg_size;
    guint        max_msgs;
    gboolean     create_on_subscribe;
};

G_DEFINE_FINAL_TYPE(PodMqueueModule, pod_mqueue_module, POD_TYPE_MQ_MODULE)

/* --- PodMqModule::create_broker --- */

static PodMessageBroker *
pod_mqueue_module_create_broker(PodMqModule *mq_module)
{
    PodMqueueModule *self = POD_MQUEUE_MODULE(mq_module);
    PodMqueueBroker *broker;

    broker = pod_mqueue_broker_new();
    pod_mqueue_broker_set_max_msg_size(broker, self->max_msg_size);
    pod_mqueue_broker_set_max_msgs(broker, self->max_msgs);
    pod_mqueue_broker_set_create_on_subscribe(broker, self->create_on_subscribe);

    return POD_MESSAGE_BROKER(broker);
}

/* --- PodModule::configure --- */

static void
pod_mqueue_module_configure(PodModule *module, gpointer config)
{
    PodMqueueModule *self = POD_MQUEUE_MODULE(module);
    PodConfig       *cfg;
    PodMqueueConfig *mq_config;

    if (config == NULL)
        return;

    cfg       = POD_CONFIG(config);
    mq_config = &cfg->modules.mq_mqueue;

    g_free(self->queue_prefix);
    self->queue_prefix        = g_strdup(mq_config->queue_prefix);
    self->max_msg_size        = mq_config->max_msg_size;
    self->max_msgs            = mq_config->max_msgs;
    self->create_on_subscribe = mq_config->create_on_subscribe;
}

/* --- PodModule::get_name / get_description --- */

static const gchar *
pod_mqueue_module_get_name(PodModule *module)
{
    (void)module;
    return "mq_mqueue";
}

static const gchar *
pod_mqueue_module_get_description(PodModule *module)
{
    (void)module;
    return "POSIX message queue module";
}

static const gchar *
pod_mqueue_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  mq_mqueue:\n"
        "    enabled: false\n"
        "    queue_prefix: \"/podomation\"\n"
        "    max_msg_size: 4096\n"
        "    max_msgs: 10\n"
        "    create_on_subscribe: true\n";
}

static const gchar *
pod_mqueue_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  mq_mqueue:\n"
        "    enabled: false\n"
        "    queue_prefix: \"/podomation\"    # POSIX mqueue name prefix\n"
        "    max_msg_size: 4096             # Maximum message size in bytes\n"
        "    max_msgs: 10                   # Maximum messages in queue\n"
        "    create_on_subscribe: true      # Auto-create queues on subscribe\n"
        "\n"
        "EVENTS (source, inherited from PodMqModule)\n"
        "  on_message        Message received from a POSIX message queue\n"
        "    Data: topic (string — queue name), payload (string)\n"
        "\n"
        "HANDLERS (inherited from PodMqModule)\n"
        "  publish           Send a message to a POSIX message queue\n"
        "    Params: topic (string, required — queue name),\n"
        "            payload (string, required)\n"
        "\n"
        "EXAMPLES\n"
        "  # Read from a POSIX message queue and execute commands\n"
        "  pod jobs = mq_mqueue->new(\"/myapp\");\n"
        "  jobs->on_message => process_event->execute(\"{payload}\");\n"
        "\n"
        "  # Forward mqueue messages to Gotify\n"
        "  jobs->on_message\n"
        "    => gotify->send_message(\"{payload}\", \"title: MQueue Alert\", \"priority: 7\");\n"
        "\n"
        "  # Write to a message queue from HTTP\n"
        "  pod api = http_event->new(8080);\n"
        "  api->on_post(\"/queue/send\")\n"
        "    => mq_mqueue->publish(\"tasks\", \"{body}\");\n"
        "\n"
        "NOTES\n"
        "  - Uses POSIX message queues (mq_open, mq_send, mq_receive).\n"
        "  - Queue names are prefixed: {queue_prefix}_{topic}\n"
        "  - mq_open() needs a name with one leading slash, no other\n"
        "    slashes and at most 255 characters. The module builds one:\n"
        "    the slash is added if the prefix has none, any other slash\n"
        "    becomes '_', and the name is truncated to fit.\n"
        "  - Queues are created automatically when create_on_subscribe is true.\n"
        "  - Message size is limited by max_msg_size.\n"
        "  - Constructor: new([queue_prefix[, topics]]). topics is a comma-\n"
        "    separated list of what to listen to; without it, here or in\n"
        "    the config, on_message never fires:\n"
        "    mq_mqueue->new(\"/myapp\", \"jobs,results\")\n";
}

/* --- PodModule::create_instance --- */

static PodModule *
pod_mqueue_module_create_instance(PodModule   *module,
                                   const gchar *constructor_name,
                                   GPtrArray   *constructor_args)
{
    PodModule   *instance;
    const gchar *prefix;

    (void)constructor_name;

    /* The module's configuration first, this pod's arguments on top. The
     * constructor's name was once taken for the prefix. */
    instance = pod_module_new_instance(module);

    prefix = pod_module_constructor_arg(constructor_args, 0);
    if (prefix != NULL)
    {
        PodMqueueModule *inst = POD_MQUEUE_MODULE(instance);

        g_free(inst->queue_prefix);
        inst->queue_prefix = g_strdup(prefix);
    }

    pod_module_apply_constructor_arg(instance, "topics",
                                     constructor_args, 1);

    return instance;
}

/* --- PodModule::activate override --- */

static gboolean
pod_mqueue_module_activate(PodModule *module)
{
    PodMqueueModule  *self = POD_MQUEUE_MODULE(module);
    PodMessageBroker *broker;
    GError           *error = NULL;

    /* Chain up — creates the broker and hooks up signals */
    if (!POD_MODULE_CLASS(pod_mqueue_module_parent_class)->activate(module))
        return FALSE;

    /* Connect the broker using our queue_prefix */
    broker = pod_mq_module_get_broker(POD_MQ_MODULE(self));
    if (broker != NULL && self->queue_prefix != NULL)
    {
        if (!pod_message_broker_connect(broker, self->queue_prefix, &error))
        {
            g_warning("PodMqueueModule: failed to connect: %s",
                      error != NULL ? error->message : "unknown");
            g_clear_error(&error);
            return FALSE;
        }
    }

    return TRUE;
}

/* --- GObject lifecycle --- */

static void
pod_mqueue_module_finalize(GObject *object)
{
    PodMqueueModule *self = POD_MQUEUE_MODULE(object);

    g_free(self->queue_prefix);

    G_OBJECT_CLASS(pod_mqueue_module_parent_class)->finalize(object);
}

/* --- Class and instance init --- */

static void
pod_mqueue_module_class_init(PodMqueueModuleClass *klass)
{
    GObjectClass     *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass   *module_class = POD_MODULE_CLASS(klass);
    PodMqModuleClass *mq_class     = POD_MQ_MODULE_CLASS(klass);

    object_class->finalize = pod_mqueue_module_finalize;

    module_class->activate        = pod_mqueue_module_activate;
    module_class->configure       = pod_mqueue_module_configure;
    module_class->get_name        = pod_mqueue_module_get_name;
    module_class->get_description    = pod_mqueue_module_get_description;
    module_class->get_config_example = pod_mqueue_module_get_config_example;
    module_class->get_help           = pod_mqueue_module_get_help;
    module_class->create_instance    = pod_mqueue_module_create_instance;

    mq_class->create_broker = pod_mqueue_module_create_broker;
}

static void
pod_mqueue_module_init(PodMqueueModule *self)
{
    self->queue_prefix        = NULL;
    self->max_msg_size        = 4096;
    self->max_msgs            = 10;
    self->create_on_subscribe = TRUE;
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
    return POD_TYPE_MQUEUE_MODULE;
}
