/*
 * pod-telegram-module.c - Telegram module: helpers + GObject boilerplate
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Polls the Telegram Bot API via long-polling (getUpdates) and emits
 * on_message / on_command / on_callback events; supports send, reply, and
 * send_photo handlers.
 *
 * Source logic:  pod-telegram-source.c
 * Handler logic: pod-telegram-handler.c
 */

#include <podomation.h>
#include <string.h>

#include "pod-telegram-private.h"

/* ------------------------------------------------------------------ */
/* Helpers                                                            */
/* ------------------------------------------------------------------ */

GVariant *
pod_telegram_message_data(const gchar *chat_id, const gchar *text,
                          const gchar *from, const gchar *command)
{
    GVariantBuilder b;
    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "chat_id",
                          pod_variant_new_string_lossy(chat_id != NULL ? chat_id : ""));
    g_variant_builder_add(&b, "{sv}", "text",
                          pod_variant_new_string_lossy(text != NULL ? text : ""));
    g_variant_builder_add(&b, "{sv}", "from",
                          pod_variant_new_string_lossy(from != NULL ? from : ""));
    g_variant_builder_add(&b, "{sv}", "command",
                          pod_variant_new_string_lossy(command != NULL ? command : ""));
    return g_variant_ref_sink(g_variant_builder_end(&b));
}

/* ------------------------------------------------------------------ */
/* GObject type registration                                          */
/* ------------------------------------------------------------------ */

G_DEFINE_FINAL_TYPE_WITH_CODE(PodTelegramModule, pod_telegram_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE,
                          pod_telegram_module_event_source_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          pod_telegram_module_event_handler_init))

enum
{
    PROP_0,
    PROP_TOKEN,
    N_TELEGRAM_PROPERTIES
};

static GParamSpec *telegram_properties[N_TELEGRAM_PROPERTIES] = { NULL };

static const gchar *
pod_telegram_module_get_name(PodModule *module)
{
    (void)module;
    return "telegram";
}

static const gchar *
pod_telegram_module_get_description(PodModule *module)
{
    (void)module;
    return "Telegram Bot API source + handler (long-poll getUpdates)";
}

static const gchar *
pod_telegram_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  telegram:\n"
        "    enabled: true\n";
}

static const gchar *
pod_telegram_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  telegram:\n"
        "    enabled: true\n"
        "\n"
        "CONSTRUCTOR\n"
        "  new(token)   Create a Telegram bot source + handler\n"
        "    token (string, required): Bot API token from @BotFather\n"
        "\n"
        "BACKEND\n"
        "  Telegram Bot API over HTTPS. Uses long-polling (getUpdates?timeout=20)\n"
        "  to receive updates without server-side webhooks.\n"
        "\n"
        "EVENTS (source)\n"
        "  on_message          Any incoming message with text\n"
        "  on_command          Any message whose text starts with /\n"
        "  on_command(/cmd)    Specific command, e.g. on_command(/status)\n"
        "  on_callback         Inline keyboard callback_query (chat_id, data)\n"
        "    Data: chat_id, text, from, command\n"
        "\n"
        "HANDLERS\n"
        "  send        Send a message to a chat\n"
        "    Params: chat_id (string, required), text (string, required)\n"
        "  reply       Reply to the last received message\n"
        "    Params: text (string, required)\n"
        "  send_photo  Send a photo by URL to a chat\n"
        "    Params: chat_id (string, required), photo_url (string, required)\n"
        "\n"
        "EXAMPLES\n"
        "  pod bot = telegram->new(\"BOT_TOKEN\");\n"
        "  bot->on_command(\"/status\") => telegram->reply(\"all systems go\");\n"
        "  bot->on_message => log->write_info(\"{event->from}: {event->text}\");\n"
        "\n"
        "NOTES\n"
        "  - Obtain your bot token from @BotFather on Telegram.\n"
        "  - Quote on_command arguments including the slash, e.g. on_command(\"/start\").\n"
        "  - send, reply, and send_photo deliver real messages; do not use in tests.\n";
}

static gboolean
pod_telegram_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_telegram_module_deactivate(PodModule *module)
{
    PodTelegramModule *self = POD_TELEGRAM_MODULE(module);
    if (self->monitoring)
    {
        PodEventSourceInterface *iface =
            POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(self));
        if (iface->stop != NULL)
            iface->stop(POD_EVENT_SOURCE(self));
    }
}

static void
pod_telegram_module_configure(PodModule *module, gpointer config)
{
    (void)module;
    (void)config;
}

static PodModule *
pod_telegram_module_create_instance(PodModule   *self,
                                    const gchar *constructor_name,
                                    GPtrArray   *constructor_args)
{
    PodModule *instance;

    (void)constructor_name;

    /* The module's configuration first, this pod's arguments on top. */
    instance = pod_module_new_instance(self);
    pod_module_apply_constructor_arg(instance, "token",
                                     constructor_args, 0);

    return instance;
}

static const PodConstructorParamInfo telegram_constructor_params[] = {
    { "token", "string", "Telegram Bot API token from @BotFather", TRUE }
};

static const PodConstructorParamInfo *
pod_telegram_module_get_constructor_params(PodModule *self, guint *n_params)
{
    (void)self;
    *n_params = G_N_ELEMENTS(telegram_constructor_params);
    return telegram_constructor_params;
}

static void
pod_telegram_module_get_property(GObject *object, guint prop_id,
                                 GValue *value, GParamSpec *pspec)
{
    PodTelegramModule *self = POD_TELEGRAM_MODULE(object);
    switch (prop_id)
    {
    case PROP_TOKEN:
        g_value_set_string(value, self->token);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_telegram_module_set_property(GObject *object, guint prop_id,
                                 const GValue *value, GParamSpec *pspec)
{
    PodTelegramModule *self = POD_TELEGRAM_MODULE(object);
    switch (prop_id)
    {
    case PROP_TOKEN:
        g_free(self->token);
        self->token = g_value_dup_string(value);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_telegram_module_dispose(GObject *object)
{
    PodTelegramModule *self = POD_TELEGRAM_MODULE(object);
    if (self->monitoring)
    {
        PodEventSourceInterface *iface =
            POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(self));
        if (iface->stop != NULL)
            iface->stop(POD_EVENT_SOURCE(self));
    }
    g_clear_object(&self->session);
    g_clear_pointer(&self->token, g_free);
    g_clear_pointer(&self->api_base, g_free);
    g_clear_pointer(&self->last_chat_id, g_free);
    G_OBJECT_CLASS(pod_telegram_module_parent_class)->dispose(object);
}

static void
pod_telegram_module_class_init(PodTelegramModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->get_property = pod_telegram_module_get_property;
    object_class->set_property = pod_telegram_module_set_property;
    object_class->dispose      = pod_telegram_module_dispose;

    module_class->get_name           = pod_telegram_module_get_name;
    module_class->get_description    = pod_telegram_module_get_description;
    module_class->get_config_example = pod_telegram_module_get_config_example;
    module_class->get_help           = pod_telegram_module_get_help;
    module_class->activate           = pod_telegram_module_activate;
    module_class->deactivate         = pod_telegram_module_deactivate;
    module_class->configure          = pod_telegram_module_configure;
    module_class->create_instance    = pod_telegram_module_create_instance;
    module_class->get_constructor_params =
        pod_telegram_module_get_constructor_params;

    telegram_properties[PROP_TOKEN] =
        g_param_spec_string("token", "Token", "Telegram Bot API token", "",
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT |
                            G_PARAM_STATIC_STRINGS);

    g_object_class_install_properties(object_class, N_TELEGRAM_PROPERTIES,
                                      telegram_properties);
}

static void
pod_telegram_module_init(PodTelegramModule *self)
{
    self->token        = g_strdup("");
    self->offset       = 0;
    self->last_chat_id = NULL;
    self->monitoring   = FALSE;
    self->context      = NULL;
    self->session      = NULL;
    self->retry_first_ms = TELEGRAM_RETRY_FIRST_MS;
    self->retry_most_ms  = TELEGRAM_RETRY_MOST_MS;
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
    return POD_TYPE_TELEGRAM_MODULE;
}
