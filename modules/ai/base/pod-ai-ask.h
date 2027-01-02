/*
 * pod-ai-ask.h - One question to a model, and its answer
 *
 * Copyright (C) 2027
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * For the handlers that ask a model and cannot go on without what it says
 * (ai_classify, ai_digest). The pipe is parked while the model thinks, and
 * the work is done on a thread of its own: ai-glib's calls are asynchronous,
 * but it reads its configuration files and parses the answers wherever it is
 * called, and those can be of any size.
 */

#pragma once

#include <podomation.h>

#include "pod-ai-provider.h"

/*
 * How long is waited for a model at the very most, in seconds. ai-glib's own
 * timeout (120 s unless it is configured) is for one that says nothing; one
 * that goes on sending a byte now and then is never silent. Where ai-glib's
 * is longer than this, it counts instead.
 */
#ifndef POD_AI_ASK_LIMIT   /* a test cannot wait that long */
#define POD_AI_ASK_LIMIT (600)
#endif

typedef struct
{
    gchar    *provider;
    gchar    *model;
    gchar    *api_key;
    gchar    *system_prompt;
    gchar    *text;
    gint      max_tokens;
    gboolean  strip;      /* no white space around the answer */
} PodAiQuestion;

/* How many bytes an answer may have. A label or a summary is short (64 and
 * 1024 tokens are asked for). ai-glib parses it on the thread of its pipe, 64
 * of them at once, and JSON takes some hundred times its size there. */
#define POD_AI_ASK_MAX ((guint64)128 * 1024)

/* The answer, for the loop that waits for it. */
typedef struct
{
    GMainLoop    *loop;
    GCancellable *cancellable;
    AiResponse   *response;
    GError       *error;
    gboolean      timed_out;
} PodAiAnswer;

static inline void
pod_ai_question_free(gpointer data)
{
    PodAiQuestion *q = (PodAiQuestion *)data;

    g_free(q->provider);
    g_free(q->model);
    g_free(q->api_key);
    g_free(q->system_prompt);
    g_free(q->text);
    g_free(q);
}

static inline void
pod_ai_answered(GObject      *source,
                GAsyncResult *result,
                gpointer      user_data)
{
    PodAiAnswer *answer = (PodAiAnswer *)user_data;

    answer->response = ai_provider_chat_finish(AI_PROVIDER(source), result,
                                               &answer->error);
    g_main_loop_quit(answer->loop);
}

static inline gboolean
pod_ai_out_of_time(gpointer user_data)
{
    PodAiAnswer *answer = (PodAiAnswer *)user_data;

    answer->timed_out = TRUE;
    g_cancellable_cancel(answer->cancellable);
    return G_SOURCE_REMOVE;
}

/* On the context the request runs on, not on the thread that gives up. */
static inline gboolean
pod_ai_given_up(GCancellable *cancellable,
                gpointer      user_data)
{
    PodAiAnswer *answer = (PodAiAnswer *)user_data;

    (void)cancellable;
    g_cancellable_cancel(answer->cancellable);
    return G_SOURCE_REMOVE;
}

/*
 * A PodPendingWork: asks the #PodAiQuestion @data. ai-glib is driven on a
 * context of its own, which nothing else runs on.
 */
static inline GVariant *
pod_ai_ask_work(gpointer       data,
                GCancellable  *cancellable,
                GError       **error)
{
    PodAiQuestion           *q        = (PodAiQuestion *)data;
    g_autoptr(AiProvider)    provider = NULL;
    g_autoptr(AiMessage)     message  = NULL;
    g_autoptr(GMainContext)  context  = NULL;
    g_autoptr(GSource)       deadline = NULL;
    g_autoptr(GSource)       given_up = NULL;
    g_autofree gchar        *text     = NULL;
    GList                   *messages;
    PodAiAnswer              answer;
    guint                    limit    = POD_AI_ASK_LIMIT;

    provider = pod_ai_provider_new(q->provider, q->api_key, NULL, TRUE, error);
    if (provider == NULL)
        return NULL;
    if (q->model != NULL && q->model[0] != '\0')
        ai_client_set_model(AI_CLIENT(provider), q->model);
    ai_client_set_max_response_bytes(AI_CLIENT(provider), POD_AI_ASK_MAX);
    limit = MAX(limit, ai_config_get_timeout(
                           ai_client_get_config(AI_CLIENT(provider))));

    context            = g_main_context_new();
    answer.loop        = g_main_loop_new(context, FALSE);
    answer.cancellable = g_cancellable_new();
    answer.response    = NULL;
    answer.error       = NULL;
    answer.timed_out   = FALSE;
    message            = ai_message_new_user(q->text);
    messages           = g_list_append(NULL, message);

    g_main_context_push_thread_default(context);

    if (cancellable != NULL)
    {
        given_up = g_cancellable_source_new(cancellable);
        g_source_set_callback(given_up, G_SOURCE_FUNC(pod_ai_given_up),
                              &answer, NULL);
        g_source_attach(given_up, context);
    }
    deadline = g_timeout_source_new_seconds(limit);
    g_source_set_callback(deadline, pod_ai_out_of_time, &answer, NULL);
    g_source_attach(deadline, context);

    ai_provider_chat_async(provider, messages, q->system_prompt,
                           q->max_tokens, NULL, answer.cancellable,
                           pod_ai_answered, &answer);
    g_main_loop_run(answer.loop);

    g_source_destroy(deadline);
    if (given_up != NULL)
        g_source_destroy(given_up);
    g_main_context_pop_thread_default(context);

    g_list_free(messages);
    g_main_loop_unref(answer.loop);
    g_object_unref(answer.cancellable);

    if (answer.response == NULL)
    {
        if (answer.timed_out)
        {
            g_clear_error(&answer.error);
            answer.error = g_error_new(G_IO_ERROR, G_IO_ERROR_TIMED_OUT,
                                       "no answer within %u s", limit);
        }
        g_propagate_error(error, answer.error);
        return NULL;
    }

    text = ai_response_get_text(answer.response);
    g_object_unref(answer.response);
    if (text == NULL)
    {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA,
                            "the answer has no text");
        return NULL;
    }
    return pod_variant_new_string_lossy(q->strip ? g_strstrip(text) : text);
}

/**
 * pod_ai_ask:
 * @caller: the module that asks, for the log
 * @provider: the provider's name
 * @model: (nullable): its model
 * @api_key: (nullable): the key for it
 * @system_prompt: (transfer full): what the model is to do
 * @text: what to do it with
 * @max_tokens: how long its answer may be
 * @strip: whether white space around the answer is dropped
 *
 * Asks a model. The pipe of the handler that calls this is parked until
 * there is an answer, where it can be (pod_pending_run()).
 *
 * Returns: (transfer full) (nullable): the answer, a string, or %NULL if
 *   there is none, which has been logged
 */
static inline GVariant *
pod_ai_ask(const gchar *caller,
           const gchar *provider,
           const gchar *model,
           const gchar *api_key,
           gchar       *system_prompt,
           const gchar *text,
           gint         max_tokens,
           gboolean     strip)
{
    PodAiQuestion     *q      = g_new0(PodAiQuestion, 1);
    GVariant          *answer = NULL;
    g_autoptr(GError)  error  = NULL;

    q->provider      = g_strdup(provider != NULL ? provider : "claude");
    q->model         = g_strdup(model);
    q->api_key       = g_strdup(api_key);
    q->system_prompt = system_prompt;
    q->text          = g_strdup(text);
    q->max_tokens    = max_tokens;
    q->strip         = strip;

    /* No limit here: the work sees to its own, which ai-glib's
     * configuration has a say in, and that is read there. */
    if (pod_pending_run(0, pod_ai_ask_work, q, pod_ai_question_free,
                        &answer, &error))
        return answer;

    /* Given up by the engine: nothing is wrong with the model. */
    if (g_error_matches(error, G_IO_ERROR, G_IO_ERROR_CANCELLED))
        g_debug("%s: given up", caller);
    else
        g_warning("%s: LLM request failed: %s", caller, error->message);
    return NULL;
}
