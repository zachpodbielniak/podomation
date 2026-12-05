/*
 * pod-ai-module.c - Abstract base class for AI modules
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Provides the common plumbing for AI-backed modules. Implements
 * PodEventSource (emitting on_response, on_chunk, on_error) and
 * PodEventHandler (handling complete, chat, reset). Concrete
 * subclasses override create_provider() to supply the specific
 * AiProvider implementation.
 */

#include <podomation.h>
#include <ai-glib.h>

#include "pod-ai-module.h"

/* --- Forward declarations for interface init --- */

static void pod_ai_module_event_source_init  (PodEventSourceInterface  *iface);
static void pod_ai_module_event_handler_init (PodEventHandlerInterface *iface);

/* --- Private data --- */

typedef struct _PodAiModulePrivate PodAiModulePrivate;

struct _PodAiModulePrivate
{
    AiProvider   *provider;
    GList        *messages;       /* GList of AiMessage* */
    gchar        *system_prompt;
    guint         max_tokens;
    GMainContext *context;
};

G_DEFINE_ABSTRACT_TYPE_WITH_CODE(PodAiModule, pod_ai_module, POD_TYPE_MODULE,
    G_ADD_PRIVATE(PodAiModule)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE,  pod_ai_module_event_source_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER, pod_ai_module_event_handler_init))

/* --- Supported event names --- */

static const gchar *source_events[]  = { "on_response", "on_chunk", "on_error", NULL };
static const gchar *handler_events[] = { "complete", "chat", "reset", NULL };

/* --- Helper: free message list --- */

static void
free_message_list(GList *messages)
{
    g_list_free_full(messages, g_object_unref);
}

/* --- Helper: build result GVariant from AiResponse --- */

static GVariant *
build_response_variant(PodAiModule *self,
                       AiResponse  *response)
{
    PodAiModuleClass *klass = POD_AI_MODULE_GET_CLASS(self);
    GVariantBuilder builder;
    g_autofree gchar *text = NULL;
    const gchar *model;
    AiUsage *usage;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));

    text = ai_response_get_text(response);
    g_variant_builder_add(&builder, "{sv}", "text",
                          pod_variant_new_string_lossy(text != NULL ? text : ""));

    model = ai_response_get_model(response);
    if (model != NULL)
        g_variant_builder_add(&builder, "{sv}", "model",
                              pod_variant_new_string_lossy(model));

    g_variant_builder_add(&builder, "{sv}", "stop_reason",
                          pod_variant_new_string_lossy(
                              ai_stop_reason_to_string(
                                  ai_response_get_stop_reason(response))));

    usage = ai_response_get_usage(response);
    if (usage != NULL)
    {
        g_variant_builder_add(&builder, "{sv}", "input_tokens",
                              g_variant_new_uint32(
                                  (guint32)ai_usage_get_input_tokens(usage)));
        g_variant_builder_add(&builder, "{sv}", "output_tokens",
                              g_variant_new_uint32(
                                  (guint32)ai_usage_get_output_tokens(usage)));
    }

    /* Let subclasses add extra fields (session_id, cost_usd, etc.) */
    if (klass->build_result != NULL)
        klass->build_result(self, response, &builder);

    return g_variant_builder_end(&builder);
}

/* --- Async chat callback --- */

typedef struct
{
    PodAiModule *module;
    gchar       *event_name;
    gboolean     is_stateful;  /* TRUE for "chat", FALSE for "complete" */
    AiMessage   *user_msg;     /* owned ref for "chat" mode */
    GTask       *task;         /* engine completion task — must be completed */
} AiChatCallbackData;

static void
ai_chat_callback_data_free(AiChatCallbackData *data)
{
    g_clear_object(&data->user_msg);
    g_clear_object(&data->task);
    g_free(data->event_name);
    g_free(data);
}

static void
on_chat_complete(GObject      *source,
                 GAsyncResult *result,
                 gpointer      user_data)
{
    AiChatCallbackData *data = user_data;
    PodAiModule        *self = data->module;
    PodAiModulePrivate *priv = pod_ai_module_get_instance_private(self);
    g_autoptr(GError)   error = NULL;
    AiResponse         *response;
    GVariant           *event_data;

    response = ai_provider_chat_finish(AI_PROVIDER(source), result, &error);
    if (response == NULL)
    {
        /* Emit on_error */
        GVariantBuilder eb;

        g_variant_builder_init(&eb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&eb, "{sv}", "error",
                              pod_variant_new_string_lossy(
                                  error != NULL ? error->message : "unknown error"));
        g_variant_builder_add(&eb, "{sv}", "event_name",
                              pod_variant_new_string_lossy(data->event_name));

        event_data = g_variant_ref_sink(g_variant_builder_end(&eb));
        g_signal_emit_by_name(self, "event-fired", "on_error", event_data);
        g_variant_unref(event_data);

        /* Unblock the engine's dispatch loop */
        g_task_return_boolean(data->task, FALSE);
        ai_chat_callback_data_free(data);
        return;
    }

    /* For stateful "chat": append assistant response to history */
    if (data->is_stateful)
    {
        g_autofree gchar *response_text = ai_response_get_text(response);
        AiMessage *assistant_msg;

        assistant_msg = ai_message_new_assistant(
            response_text != NULL ? response_text : "");
        priv->messages = g_list_append(priv->messages, assistant_msg);
    }

    /* Build and emit on_response */
    event_data = g_variant_ref_sink(build_response_variant(self, response));
    g_signal_emit_by_name(self, "event-fired", "on_response", event_data);
    g_variant_unref(event_data);

    g_object_unref(response);

    /* Unblock the engine's dispatch loop */
    g_task_return_boolean(data->task, TRUE);
    ai_chat_callback_data_free(data);
}

/* --- PodEventSource interface --- */

static gboolean
pod_ai_module_source_start(PodEventSource  *source,
                           GMainContext    *context,
                           GError         **error)
{
    PodAiModule        *self = POD_AI_MODULE(source);
    PodAiModulePrivate *priv = pod_ai_module_get_instance_private(self);

    (void)error;

    priv->context = context;
    return TRUE;
}

static void
pod_ai_module_source_stop(PodEventSource *source)
{
    PodAiModule        *self = POD_AI_MODULE(source);
    PodAiModulePrivate *priv = pod_ai_module_get_instance_private(self);

    priv->context = NULL;
}

static PodEventKind
pod_ai_module_source_get_event_kind(PodEventSource *source)
{
    (void)source;
    return POD_EVENT_KIND_MESSAGE;
}

static const gchar *const *
pod_ai_module_source_get_supported_events(PodEventSource *source)
{
    (void)source;
    return source_events;
}

static void
pod_ai_module_event_source_init(PodEventSourceInterface *iface)
{
    iface->start                = pod_ai_module_source_start;
    iface->stop                 = pod_ai_module_source_stop;
    iface->get_event_kind       = pod_ai_module_source_get_event_kind;
    iface->get_supported_events = pod_ai_module_source_get_supported_events;
}

/* --- PodEventHandler interface: async native --- */

static void
pod_ai_module_handle_event_async(PodEventHandler     *handler,
                                 const gchar         *event_name,
                                 GVariant            *event_data,
                                 GVariant            *params,
                                 GCancellable        *cancellable,
                                 GAsyncReadyCallback  callback,
                                 gpointer             user_data)
{
    PodAiModule        *self = POD_AI_MODULE(handler);
    PodAiModulePrivate *priv = pod_ai_module_get_instance_private(self);
    const gchar        *prompt = NULL;
    GList              *send_messages = NULL;
    AiChatCallbackData *cb_data;
    GTask              *task;
    gint                max_tokens;

    if (priv->provider == NULL)
    {
        /* Still need to complete the task so the engine doesn't hang */
        task = g_task_new(handler, cancellable, callback, user_data);
        g_task_return_boolean(task, FALSE);
        g_object_unref(task);
        return;
    }

    /* Handle "reset" — synchronous, just clear history */
    if (g_strcmp0(event_name, "reset") == 0)
    {
        free_message_list(priv->messages);
        priv->messages = NULL;

        /* Complete the async operation immediately */
        task = g_task_new(handler, cancellable, callback, user_data);
        g_task_return_boolean(task, TRUE);
        g_object_unref(task);
        return;
    }

    /* Extract prompt from params or event_data.
     * The engine packs DSL handler args as a string tuple, e.g.
     * complete("What is 2+2?") → ("What is 2+2?",).  API callers
     * may pass a dict with a "prompt" key instead. */
    if (params != NULL)
    {
        if (g_variant_is_of_type(params, G_VARIANT_TYPE("a{sv}")))
        {
            g_variant_lookup(params, "prompt", "&s", &prompt);
        }
        else if (g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE) &&
                 g_variant_n_children(params) > 0)
        {
            g_variant_get_child(params, 0, "&s", &prompt);
        }
    }

    if (prompt == NULL && event_data != NULL &&
        g_variant_is_of_type(event_data, G_VARIANT_TYPE("a{sv}")))
        g_variant_lookup(event_data, "payload", "&s", &prompt);

    if (prompt == NULL || prompt[0] == '\0')
    {
        g_warning("PodAiModule: %s event missing prompt", event_name);
        task = g_task_new(handler, cancellable, callback, user_data);
        g_task_return_boolean(task, FALSE);
        g_object_unref(task);
        return;
    }

    max_tokens = (gint)priv->max_tokens;
    if (max_tokens <= 0)
        max_tokens = 4096;

    /* Create the GTask that will unblock the engine's dispatch loop */
    task = g_task_new(handler, cancellable, callback, user_data);

    cb_data = g_new0(AiChatCallbackData, 1);
    cb_data->module     = self;
    cb_data->event_name = g_strdup(event_name);
    cb_data->task       = task;  /* cb_data takes ownership */

    if (g_strcmp0(event_name, "chat") == 0)
    {
        /* Stateful: append user message to history, send full history */
        AiMessage *user_msg = ai_message_new_user(prompt);
        priv->messages = g_list_append(priv->messages, g_object_ref(user_msg));

        cb_data->is_stateful = TRUE;
        cb_data->user_msg    = user_msg;
        send_messages        = priv->messages;
    }
    else
    {
        /* Stateless "complete": one-shot message list */
        AiMessage *user_msg = ai_message_new_user(prompt);
        send_messages = g_list_append(NULL, user_msg);

        cb_data->is_stateful = FALSE;
        cb_data->user_msg    = user_msg;
    }

    ai_provider_chat_async(
        priv->provider,
        send_messages,
        priv->system_prompt,
        max_tokens,
        NULL,  /* no tools */
        cancellable,
        on_chat_complete,
        cb_data
    );

    /* For "complete" mode, free the temp list wrapper (not the message) */
    if (!cb_data->is_stateful)
        g_list_free(send_messages);
}

static gboolean
pod_ai_module_handle_event_finish(PodEventHandler  *handler,
                                  GAsyncResult     *result,
                                  GVariant        **out_result,
                                  GError          **error)
{
    (void)handler;

    if (out_result != NULL)
        *out_result = NULL;

    if (G_IS_TASK(result))
        return g_task_propagate_boolean(G_TASK(result), error);

    return TRUE;
}

static gboolean
pod_ai_module_handler_handle_event(PodEventHandler  *handler,
                                   const gchar      *event_name,
                                   GVariant         *event_data,
                                   GVariant         *params,
                                   GVariant        **result)
{
    /* Sync handler: only supports "reset" */
    if (g_strcmp0(event_name, "reset") == 0)
    {
        PodAiModule        *self = POD_AI_MODULE(handler);
        PodAiModulePrivate *priv = pod_ai_module_get_instance_private(self);

        free_message_list(priv->messages);
        priv->messages = NULL;

        if (result != NULL)
            *result = NULL;
        return TRUE;
    }

    (void)event_data;
    (void)params;

    /* complete and chat are async-only */
    if (result != NULL)
        *result = NULL;

    return FALSE;
}

static const gchar *const *
pod_ai_module_handler_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return handler_events;
}

static const PodHandlerParamInfo *
pod_ai_module_get_handler_params(PodEventHandler *self,
                                 const gchar     *handler_name,
                                 guint           *n_params)
{
	static const PodHandlerParamInfo complete_params[] = {
		{ "prompt", "string", "Text prompt to send for completion", TRUE }
	};
	static const PodHandlerParamInfo chat_params[] = {
		{ "prompt", "string", "User message to add to conversation", TRUE }
	};

	(void)self;

	if (g_strcmp0(handler_name, "complete") == 0)
	{
		*n_params = G_N_ELEMENTS(complete_params);
		return complete_params;
	}
	else if (g_strcmp0(handler_name, "chat") == 0)
	{
		*n_params = G_N_ELEMENTS(chat_params);
		return chat_params;
	}

	/* reset: no params */
	*n_params = 0;
	return NULL;
}

static void
pod_ai_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event           = pod_ai_module_handler_handle_event;
    iface->get_supported_handlers = pod_ai_module_handler_get_supported_handlers;
    iface->get_handler_params     = pod_ai_module_get_handler_params;
    iface->handle_event_async     = pod_ai_module_handle_event_async;
    iface->handle_event_finish    = pod_ai_module_handle_event_finish;
}

/* --- PodModule virtual method overrides --- */

static gboolean
pod_ai_module_activate(PodModule *module)
{
    PodAiModule        *self  = POD_AI_MODULE(module);
    PodAiModulePrivate *priv  = pod_ai_module_get_instance_private(self);
    PodAiModuleClass   *klass = POD_AI_MODULE_GET_CLASS(self);

    if (klass->create_provider == NULL)
    {
        g_warning("PodAiModule: subclass does not implement create_provider");
        return FALSE;
    }

    priv->provider = klass->create_provider(self);
    if (priv->provider == NULL)
    {
        g_warning("PodAiModule: create_provider returned NULL");
        return FALSE;
    }

    return TRUE;
}

static void
pod_ai_module_deactivate(PodModule *module)
{
    PodAiModule        *self = POD_AI_MODULE(module);
    PodAiModulePrivate *priv = pod_ai_module_get_instance_private(self);

    g_clear_object(&priv->provider);
    free_message_list(priv->messages);
    priv->messages = NULL;
}

static const gchar *
pod_ai_module_get_name(PodModule *module)
{
    (void)module;
    return "ai";
}

static const gchar *
pod_ai_module_get_description(PodModule *module)
{
    (void)module;
    return "Abstract AI module";
}

/* --- GObject lifecycle --- */

static void
pod_ai_module_dispose(GObject *object)
{
    PodAiModule        *self = POD_AI_MODULE(object);
    PodAiModulePrivate *priv = pod_ai_module_get_instance_private(self);

    g_clear_object(&priv->provider);
    if (priv->messages != NULL)
    {
        free_message_list(priv->messages);
        priv->messages = NULL;
    }

    G_OBJECT_CLASS(pod_ai_module_parent_class)->dispose(object);
}

static void
pod_ai_module_finalize(GObject *object)
{
    PodAiModule        *self = POD_AI_MODULE(object);
    PodAiModulePrivate *priv = pod_ai_module_get_instance_private(self);

    g_free(priv->system_prompt);

    G_OBJECT_CLASS(pod_ai_module_parent_class)->finalize(object);
}

/* --- Class and instance init --- */

static void
pod_ai_module_class_init(PodAiModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->dispose  = pod_ai_module_dispose;
    object_class->finalize = pod_ai_module_finalize;

    module_class->activate        = pod_ai_module_activate;
    module_class->deactivate      = pod_ai_module_deactivate;
    module_class->get_name        = pod_ai_module_get_name;
    module_class->get_description = pod_ai_module_get_description;

    klass->create_provider = NULL;
    klass->build_result    = NULL;
}

static void
pod_ai_module_init(PodAiModule *self)
{
    PodAiModulePrivate *priv = pod_ai_module_get_instance_private(self);

    priv->provider      = NULL;
    priv->messages      = NULL;
    priv->system_prompt = NULL;
    priv->max_tokens    = 0;
    priv->context       = NULL;
}

/* --- Public API --- */

AiProvider *
pod_ai_module_get_provider(PodAiModule *self)
{
    PodAiModulePrivate *priv;

    g_return_val_if_fail(POD_IS_AI_MODULE(self), NULL);

    priv = pod_ai_module_get_instance_private(self);
    return priv->provider;
}

void
pod_ai_module_clear_history(PodAiModule *self)
{
    PodAiModulePrivate *priv;

    g_return_if_fail(POD_IS_AI_MODULE(self));

    priv = pod_ai_module_get_instance_private(self);
    free_message_list(priv->messages);
    priv->messages = NULL;
}

/* Package-private setters used by concrete subclasses in configure() */

void
pod_ai_module_set_system_prompt(PodAiModule *self,
                                const gchar *prompt)
{
    PodAiModulePrivate *priv = pod_ai_module_get_instance_private(self);

    g_free(priv->system_prompt);
    priv->system_prompt = g_strdup(prompt);
}

void
pod_ai_module_set_max_tokens(PodAiModule *self,
                             guint        max_tokens)
{
    PodAiModulePrivate *priv = pod_ai_module_get_instance_private(self);

    priv->max_tokens = max_tokens;
}

const gchar *
pod_ai_module_get_system_prompt(PodAiModule *self)
{
    PodAiModulePrivate *priv = pod_ai_module_get_instance_private(self);

    return priv->system_prompt;
}

guint
pod_ai_module_get_max_tokens(PodAiModule *self)
{
    PodAiModulePrivate *priv = pod_ai_module_get_instance_private(self);

    return priv->max_tokens;
}

/* --- Provider option pass-through --- */

/*
 * Properties every ai-glib client inherits but that this module already
 * drives through its own named config keys. Listing them in help would
 * invite setting the same thing two ways, with the option silently winning.
 */
static gboolean
option_is_shadowed(const gchar *name)
{
    static const gchar *const shadowed[] = {
        "model", "system-prompt", "max-tokens", "session-id",
        "session-persistence", "working-directory", "config",
        NULL
    };
    guint i;

    for (i = 0; shadowed[i] != NULL; i++)
    {
        if (g_strcmp0(name, shadowed[i]) == 0)
            return TRUE;
    }

    return FALSE;
}

/*
 * Convert a config string into @pspec's declared type.
 *
 * Everything arriving from YAML or the DSL is a string, so this is where
 * the property's own type decides how to read it. Booleans accept the
 * spellings a config author actually writes; numbers are parsed strictly so
 * a typo becomes an error rather than a zero.
 */
static gboolean
option_value_from_string(GParamSpec  *pspec,
                         const gchar *text,
                         GValue      *out_value)
{
    GType type = G_PARAM_SPEC_VALUE_TYPE(pspec);

    g_value_init(out_value, type);

    if (type == G_TYPE_STRING)
    {
        g_value_set_string(out_value, text);
        return TRUE;
    }

    if (type == G_TYPE_BOOLEAN)
    {
        if (g_ascii_strcasecmp(text, "true") == 0 ||
            g_ascii_strcasecmp(text, "yes") == 0 ||
            g_strcmp0(text, "1") == 0)
        {
            g_value_set_boolean(out_value, TRUE);
            return TRUE;
        }
        if (g_ascii_strcasecmp(text, "false") == 0 ||
            g_ascii_strcasecmp(text, "no") == 0 ||
            g_strcmp0(text, "0") == 0)
        {
            g_value_set_boolean(out_value, FALSE);
            return TRUE;
        }
        return FALSE;
    }

    if (type == G_TYPE_INT || type == G_TYPE_UINT ||
        type == G_TYPE_INT64 || type == G_TYPE_UINT64)
    {
        gchar  *end = NULL;
        gint64  parsed;

        parsed = g_ascii_strtoll(text, &end, 10);
        if (end == text || *end != '\0')
            return FALSE;

        if (type == G_TYPE_INT)
            g_value_set_int(out_value, (gint)parsed);
        else if (type == G_TYPE_UINT)
            g_value_set_uint(out_value, (guint)parsed);
        else if (type == G_TYPE_INT64)
            g_value_set_int64(out_value, parsed);
        else
            g_value_set_uint64(out_value, (guint64)parsed);

        return TRUE;
    }

    if (type == G_TYPE_DOUBLE || type == G_TYPE_FLOAT)
    {
        gchar   *end = NULL;
        gdouble  parsed;

        parsed = g_ascii_strtod(text, &end);
        if (end == text || *end != '\0')
            return FALSE;

        if (type == G_TYPE_DOUBLE)
            g_value_set_double(out_value, parsed);
        else
            g_value_set_float(out_value, (gfloat)parsed);

        return TRUE;
    }

    /* Enums are reachable by nick or by name, which is friendlier in a
     * config file than the integer value. */
    if (G_TYPE_IS_ENUM(type))
    {
        g_autoptr(GEnumClass) klass = g_type_class_ref(type);
        GEnumValue           *ev;

        ev = g_enum_get_value_by_nick(klass, text);
        if (ev == NULL)
            ev = g_enum_get_value_by_name(klass, text);
        if (ev == NULL)
            return FALSE;

        g_value_set_enum(out_value, ev->value);
        return TRUE;
    }

    return FALSE;
}

/*
 * Comma-separated list of every property a caller may set, for the warning
 * on an unknown name. Mirrors what ai-glib's own `ai --set` prints.
 */
static gchar *
settable_option_names(GObjectClass *klass)
{
    g_autofree GParamSpec **specs = NULL;
    g_autoptr(GString)      out = NULL;
    guint                   n = 0;
    guint                   i;

    out   = g_string_new(NULL);
    specs = g_object_class_list_properties(klass, &n);

    for (i = 0; i < n; i++)
    {
        if (!(specs[i]->flags & G_PARAM_WRITABLE))
            continue;
        if (option_is_shadowed(g_param_spec_get_name(specs[i])))
            continue;

        if (out->len > 0)
            g_string_append(out, ", ");
        g_string_append(out, g_param_spec_get_name(specs[i]));
    }

    return g_strdup(out->str);
}

guint
pod_ai_module_apply_options(GObject     *provider,
                            GHashTable  *options,
                            const gchar *module_name)
{
    GObjectClass   *klass;
    GHashTableIter  iter;
    gpointer        key;
    gpointer        value;
    guint           applied = 0;

    g_return_val_if_fail(G_IS_OBJECT(provider), 0);

    if (options == NULL || g_hash_table_size(options) == 0)
        return 0;

    if (module_name == NULL)
        module_name = "ai";

    klass = G_OBJECT_GET_CLASS(provider);

    g_hash_table_iter_init(&iter, options);
    while (g_hash_table_iter_next(&iter, &key, &value))
    {
        const gchar      *name = key;
        const gchar      *text = value;
        g_autofree gchar *prop_name = NULL;
        GParamSpec       *pspec;
        GValue            gvalue = G_VALUE_INIT;

        /* Config files spell things with underscores; GObject uses
         * hyphens. Accept either so neither habit is wrong. */
        prop_name = g_strdelimit(g_strdup(name), "_", '-');

        pspec = g_object_class_find_property(klass, prop_name);
        if (pspec == NULL)
        {
            g_autofree gchar *known = settable_option_names(klass);

            g_warning("%s: unknown option '%s'. Settable options are: %s",
                      module_name, name, known);
            continue;
        }

        if (!(pspec->flags & G_PARAM_WRITABLE))
        {
            g_warning("%s: option '%s' is read-only", module_name, name);
            continue;
        }

        if (!option_value_from_string(pspec, text, &gvalue))
        {
            g_warning("%s: option '%s' expects a %s, got \"%s\"",
                      module_name, name,
                      g_type_name(G_PARAM_SPEC_VALUE_TYPE(pspec)), text);
            g_value_unset(&gvalue);
            continue;
        }

        g_object_set_property(provider, prop_name, &gvalue);
        g_value_unset(&gvalue);
        applied++;
    }

    return applied;
}

/*
 * The type name a config author would recognise. GObject's own names
 * ("gchararray", "gboolean") describe the C type rather than what belongs
 * in a YAML value.
 */
static const gchar *
option_type_label(GParamSpec *pspec)
{
    GType type = G_PARAM_SPEC_VALUE_TYPE(pspec);

    if (type == G_TYPE_STRING)
        return "string";
    if (type == G_TYPE_BOOLEAN)
        return "boolean";
    if (type == G_TYPE_DOUBLE || type == G_TYPE_FLOAT)
        return "number";
    if (type == G_TYPE_INT || type == G_TYPE_UINT ||
        type == G_TYPE_INT64 || type == G_TYPE_UINT64)
        return "integer";
    if (G_TYPE_IS_ENUM(type))
        return "enum";

    return g_type_name(type);
}

gchar *
pod_ai_module_describe_options(GType        client_type,
                               const gchar *indent)
{
    g_autoptr(GString)     out = NULL;
    g_autofree GParamSpec **specs = NULL;
    GObjectClass          *klass;
    guint                  n = 0;
    guint                  i;

    if (indent == NULL)
        indent = "";

    out = g_string_new(NULL);

    klass = g_type_class_ref(client_type);
    if (klass == NULL)
        return g_strdup("");

    specs = g_object_class_list_properties(klass, &n);

    for (i = 0; i < n; i++)
    {
        GParamSpec  *pspec = specs[i];
        const gchar *name  = g_param_spec_get_name(pspec);
        const gchar *blurb;

        if (!(pspec->flags & G_PARAM_WRITABLE))
            continue;
        if (option_is_shadowed(name))
            continue;

        blurb = g_param_spec_get_blurb(pspec);

        g_string_append_printf(out, "%s%-30s %-8s %s\n",
                               indent, name, option_type_label(pspec),
                               blurb != NULL ? blurb : "");
    }

    g_type_class_unref(klass);

    return g_strdup(out->str);
}
