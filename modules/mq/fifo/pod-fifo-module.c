/*
 * pod-fifo-module.c - Unix FIFO message queue module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Concrete MQ module that uses Unix named pipes (FIFOs) as the
 * transport. Overrides create_broker() to return a PodFifoBroker,
 * and configure() to read PodFifoConfig settings.
 */

#include <podomation.h>

#include "pod-fifo-module.h"
#include "pod-fifo-broker.h"

/**
 * SECTION:pod-fifo-module
 * @title: PodFifoModule
 * @short_description: Unix FIFO message queue module
 *
 * #PodFifoModule is the concrete MQ module backed by Unix named pipes.
 * It creates a #PodFifoBroker and configures it with settings from
 * #PodFifoConfig (fifo directory, line-delimited mode).
 */

struct _PodFifoModule
{
    PodMqModule  parent_instance;

    gchar       *fifo_dir;
    gboolean     line_delimited;
    gboolean     create_on_subscribe;
};

G_DEFINE_FINAL_TYPE(PodFifoModule, pod_fifo_module, POD_TYPE_MQ_MODULE)

/* --- PodMqModule::create_broker --- */

static PodMessageBroker *
pod_fifo_module_create_broker(PodMqModule *mq_module)
{
    PodFifoModule *self = POD_FIFO_MODULE(mq_module);
    PodFifoBroker *broker;

    broker = pod_fifo_broker_new();
    pod_fifo_broker_set_line_delimited(broker, self->line_delimited);
    pod_fifo_broker_set_create_on_subscribe(broker, self->create_on_subscribe);

    return POD_MESSAGE_BROKER(broker);
}

/* --- PodModule::configure --- */

static void
pod_fifo_module_configure(PodModule *module, gpointer config)
{
    PodFifoModule *self = POD_FIFO_MODULE(module);
    PodConfig     *cfg;
    PodFifoConfig *fifo_config;

    if (config == NULL)
        return;

    cfg         = POD_CONFIG(config);
    fifo_config = &cfg->modules.mq_fifo;

    g_free(self->fifo_dir);
    self->fifo_dir            = g_strdup(fifo_config->fifo_dir);
    self->line_delimited      = fifo_config->line_delimited;
    self->create_on_subscribe = fifo_config->create_on_subscribe;
}

/* --- PodModule::get_name / get_description --- */

static const gchar *
pod_fifo_module_get_name(PodModule *module)
{
    (void)module;
    return "mq_fifo";
}

static const gchar *
pod_fifo_module_get_description(PodModule *module)
{
    (void)module;
    return "Unix FIFO (named pipe) message queue module";
}

static const gchar *
pod_fifo_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  mq_fifo:\n"
        "    enabled: false\n"
        "    fifo_dir: \"/tmp/podomation-fifo\"\n"
        "    line_delimited: true\n"
        "    create_on_subscribe: true\n";
}

static const gchar *
pod_fifo_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  mq_fifo:\n"
        "    enabled: false\n"
        "    fifo_dir: \"/tmp/podomation-fifo\"   # Directory for FIFO pipes\n"
        "    line_delimited: true                # Messages delimited by newlines\n"
        "    create_on_subscribe: true           # Auto-create FIFOs on subscribe\n"
        "\n"
        "EVENTS (source, inherited from PodMqModule)\n"
        "  on_message        Message received from a FIFO\n"
        "    Data: topic (string — FIFO name), payload (string)\n"
        "\n"
        "HANDLERS (inherited from PodMqModule)\n"
        "  publish           Write a message to a FIFO\n"
        "    Params: topic (string, required — FIFO name),\n"
        "            payload (string, required)\n"
        "\n"
        "EXAMPLES\n"
        "  # Read from a named pipe and log it\n"
        "  pod cmdbus = mq_fifo->new();\n"
        "  cmdbus->on_message => log->write_info(\"{payload}\");\n"
        "\n"
        "  # Forward FIFO messages to MQTT\n"
        "  cmdbus->on_message\n"
        "    => mq_mqtt->publish(\"sensors/data\", \"{payload}\");\n"
        "\n"
        "  # Write to a FIFO from an HTTP webhook\n"
        "  pod api = http_event->new(8080);\n"
        "  api->on_post(\"/fifo/send\")\n"
        "    => mq_fifo->publish(\"output\", \"{body}\");\n"
        "\n"
        "NOTES\n"
        "  - Uses POSIX named pipes (FIFOs) in the configured directory.\n"
        "  - Each topic maps to a FIFO file: {fifo_dir}/{topic}\n"
        "  - FIFOs are created automatically when create_on_subscribe is true.\n"
        "  - Line-delimited mode splits input by newlines into separate messages.\n"
        "  - Constructor: new([fifo_dir[, topics]]). topics is a comma-\n"
        "    separated list of what to listen to; without it, here or in\n"
        "    the config, on_message never fires:\n"
        "    mq_fifo->new(\"/var/spool/myapp\", \"jobs,results\")\n";
}

/* --- PodModule::create_instance --- */

static PodModule *
pod_fifo_module_create_instance(PodModule   *module,
                                 const gchar *constructor_name,
                                 GPtrArray   *constructor_args)
{
    PodModule   *instance;
    const gchar *dir;

    (void)constructor_name;

    /* The module's configuration first, this pod's arguments on top. The
     * constructor's name was once taken for the directory, so that every
     * fifo pod kept its pipes in one called "new". */
    instance = pod_module_new_instance(module);

    dir = pod_module_constructor_arg(constructor_args, 0);
    if (dir != NULL)
    {
        PodFifoModule *inst = POD_FIFO_MODULE(instance);

        g_free(inst->fifo_dir);
        inst->fifo_dir = g_strdup(dir);
    }

    pod_module_apply_constructor_arg(instance, "topics",
                                     constructor_args, 1);

    return instance;
}

/* --- PodModule::activate override --- */

static gboolean
pod_fifo_module_activate(PodModule *module)
{
    PodFifoModule    *self = POD_FIFO_MODULE(module);
    PodMessageBroker *broker;
    GError           *error = NULL;

    /* Chain up — creates the broker and hooks up signals */
    if (!POD_MODULE_CLASS(pod_fifo_module_parent_class)->activate(module))
        return FALSE;

    /* Connect the broker using our fifo_dir as the base path */
    broker = pod_mq_module_get_broker(POD_MQ_MODULE(self));
    if (broker != NULL && self->fifo_dir != NULL)
    {
        if (!pod_message_broker_connect(broker, self->fifo_dir, &error))
        {
            g_warning("PodFifoModule: failed to connect: %s",
                      error != NULL ? error->message : "unknown");
            g_clear_error(&error);
            return FALSE;
        }
    }

    return TRUE;
}

/* --- GObject lifecycle --- */

static void
pod_fifo_module_finalize(GObject *object)
{
    PodFifoModule *self = POD_FIFO_MODULE(object);

    g_free(self->fifo_dir);

    G_OBJECT_CLASS(pod_fifo_module_parent_class)->finalize(object);
}

/* --- Class and instance init --- */

static void
pod_fifo_module_class_init(PodFifoModuleClass *klass)
{
    GObjectClass     *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass   *module_class = POD_MODULE_CLASS(klass);
    PodMqModuleClass *mq_class     = POD_MQ_MODULE_CLASS(klass);

    object_class->finalize = pod_fifo_module_finalize;

    module_class->activate        = pod_fifo_module_activate;
    module_class->configure       = pod_fifo_module_configure;
    module_class->get_name        = pod_fifo_module_get_name;
    module_class->get_description    = pod_fifo_module_get_description;
    module_class->get_config_example = pod_fifo_module_get_config_example;
    module_class->get_help           = pod_fifo_module_get_help;
    module_class->create_instance    = pod_fifo_module_create_instance;

    mq_class->create_broker = pod_fifo_module_create_broker;
}

static void
pod_fifo_module_init(PodFifoModule *self)
{
    self->fifo_dir            = NULL;
    self->line_delimited      = TRUE;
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
    return POD_TYPE_FIFO_MODULE;
}
