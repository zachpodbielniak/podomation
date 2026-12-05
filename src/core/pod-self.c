/*
 * pod-self.c - Engine introspection namespace and scoped key/value stores
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#include <unistd.h>

#include <json-glib/json-glib.h>

#include "pod-self.h"
#include "pod-params.h"
#include "pod-util.h"
#include "interfaces/pod-event-handler.h"

/**
 * SECTION:pod-self
 * @title: PodSelf
 * @short_description: The always-present `self` namespace
 *
 * `self` is the engine talking about itself. It is registered like any
 * other module — it shows up in `list-modules`, answers `help-module`, and
 * the language server completes it — but it has no shared object behind it
 * and cannot be declared as a pod. It is always available.
 *
 * It provides two things.
 *
 * The **named entities** are read-only facts about the event being
 * dispatched, reached through interpolation: `{self->event_trace_id}`,
 * `{self->pod_name}`, `{self->elapsed_ms}` and so on.
 *
 * The **key/value stores** are writable, and there are two of them,
 * distinguished by how long they live:
 *
 * - the *chain* store lasts for one event chain. Everything the event
 *   triggers shares it: later bindings on the same event, pipe stages,
 *   `sync`/`parallel`/`retry` blocks, and conditional branches. It is
 *   destroyed when the chain finishes.
 * - the *pod* store lasts as long as the pod. It carries values from one
 *   event to the next, and each pod gets its own — pod A cannot see what
 *   pod B stored.
 *
 * Both are reachable from the DSL as `{self->chain[key]}` and
 * `{self->pod[key]}`, and as the flat aliases `{self_chain->key}` and
 * `{self_pod->key}`. The aliases exist because a `where` guard compares a
 * single `name->property` pair and has no index operator, so the nested
 * form cannot appear in a guard.
 */

/* Shared bucket for direct handler calls, which belong to no pod. */
#define POD_SELF_UNBOUND_POD "__unbound__"

#define POD_SELF_DEFAULT_MAX_HISTORY 512

/* --- Per-pod state --- */

/*
 * One pod's slice of self: a stable identity and the pod-lifespan store.
 * Both outlive any single event chain, which is why they hang off the
 * engine rather than off PodSelfContext.
 */
typedef struct
{
    gchar      *id;
    GHashTable *store;   /* gchar* key -> gchar* value */
} PodSelfPodState;

struct _PodSelfPodStates
{
    gint ref_count;
    GHashTable *by_name;  /* gchar* pod name -> PodSelfPodState* */
};

G_DEFINE_BOXED_TYPE(PodSelfPodStates, pod_self_pod_states,
                   pod_self_pod_states_ref, pod_self_pod_states_free)
G_DEFINE_BOXED_TYPE(PodSelfContext, pod_self_context,
                   pod_self_context_ref, pod_self_context_unref)

PodSelfPodStates *
pod_self_pod_states_ref(PodSelfPodStates *self)
{
	/* Boxed copies retain shared mutable state rather than duplicating it. */
	g_return_val_if_fail(self != NULL, NULL);
	g_atomic_int_inc(&self->ref_count);
	return self;
}

static void
pod_self_pod_state_free(gpointer data)
{
    PodSelfPodState *state = data;

    if (state == NULL)
        return;

    g_free(state->id);
    g_clear_pointer(&state->store, g_hash_table_unref);
    g_free(state);
}

PodSelfPodStates *
pod_self_pod_states_new(void)
{
    PodSelfPodStates *self;

    self = g_new0(PodSelfPodStates, 1);
    self->ref_count = 1;
    self->by_name = g_hash_table_new_full(g_str_hash, g_str_equal,
                                          g_free,
                                          pod_self_pod_state_free);

    return self;
}

void
pod_self_pod_states_free(PodSelfPodStates *self)
{
    if (self == NULL)
        return;

    if (!g_atomic_int_dec_and_test(&self->ref_count))
        return;

    g_clear_pointer(&self->by_name, g_hash_table_unref);
    g_free(self);
}

/*
 * Fetch a pod's state, creating it on first touch. Pods that never use
 * self therefore cost nothing.
 */
static PodSelfPodState *
pod_states_lookup(PodSelfPodStates *self,
                  const gchar      *pod_name)
{
    PodSelfPodState *state;

    if (self == NULL)
        return NULL;

    if (pod_name == NULL)
        pod_name = POD_SELF_UNBOUND_POD;

    state = g_hash_table_lookup(self->by_name, pod_name);
    if (state != NULL)
        return state;

    state = g_new0(PodSelfPodState, 1);
    state->id = g_uuid_string_random();
    state->store = g_hash_table_new_full(g_str_hash, g_str_equal,
                                         g_free, g_free);

    g_hash_table_insert(self->by_name, g_strdup(pod_name), state);

    return state;
}

const gchar *
pod_self_pod_states_get_id(PodSelfPodStates *self,
                           const gchar      *pod_name)
{
    PodSelfPodState *state;

    g_return_val_if_fail(self != NULL, NULL);

    state = pod_states_lookup(self, pod_name);

    return state != NULL ? state->id : NULL;
}

/* --- Step history --- */

/*
 * One completed handler call. The n8n-style "what did the previous node
 * return" question is answered from these.
 */
typedef struct
{
    gchar    *pod_name;
    gchar    *event_name;
    gchar    *module_name;
    gchar    *func_name;
    gboolean  ok;
    gint64    duration_us;
    GVariant *result;     /* (nullable), sunk */
} PodSelfStep;

static void
pod_self_step_free(gpointer data)
{
    PodSelfStep *step = data;

    if (step == NULL)
        return;

    g_free(step->pod_name);
    g_free(step->event_name);
    g_free(step->module_name);
    g_free(step->func_name);
    g_clear_pointer(&step->result, g_variant_unref);
    g_free(step);
}

/* --- Chain context --- */

struct _PodSelfContext
{
    gint              ref_count;

    gchar            *trace_id;
    gchar            *event_name;
    gchar            *source_name;
    guint64           event_seq;

    gint64            started_us;    /* monotonic, for elapsed_ms */
    gint64            started_real;  /* wall clock, epoch seconds */

    gchar            *pod_name;      /* current pod, may be NULL */

    GHashTable       *chain_store;   /* gchar* -> gchar* */
    gchar            *last_previous; /* scratch: value displaced by set() */
    GPtrArray        *steps;         /* PodSelfStep* */
    guint             step_count;    /* total, including dropped ones */
    guint             max_history;

    PodSelfPodStates *pod_states;    /* retained shared engine state */
};

PodSelfContext *
pod_self_context_new(const gchar      *event_name,
                     const gchar      *source_name,
                     guint64           event_seq,
                     PodSelfPodStates *pod_states)
{
    PodSelfContext *self;

    self = g_new0(PodSelfContext, 1);
    self->ref_count   = 1;
    self->trace_id    = g_uuid_string_random();
    self->event_name  = g_strdup(event_name != NULL ? event_name : "");
    self->source_name = g_strdup(source_name != NULL ? source_name : "");
    self->event_seq   = event_seq;
    self->started_us  = g_get_monotonic_time();
    self->started_real = g_get_real_time() / G_USEC_PER_SEC;
    self->max_history = POD_SELF_DEFAULT_MAX_HISTORY;
    self->pod_states  = pod_states != NULL ? pod_self_pod_states_ref(pod_states) : NULL;

    self->chain_store = g_hash_table_new_full(g_str_hash, g_str_equal,
                                              g_free, g_free);
    self->steps = g_ptr_array_new_with_free_func(pod_self_step_free);

    return self;
}

PodSelfContext *
pod_self_context_ref(PodSelfContext *self)
{
    g_return_val_if_fail(self != NULL, NULL);

    g_atomic_int_inc(&self->ref_count);

    return self;
}

void
pod_self_context_unref(PodSelfContext *self)
{
    if (self == NULL)
        return;

    if (!g_atomic_int_dec_and_test(&self->ref_count))
        return;

    g_free(self->trace_id);
    g_free(self->event_name);
    g_free(self->source_name);
    g_free(self->pod_name);
    g_free(self->last_previous);
    g_clear_pointer(&self->chain_store, g_hash_table_unref);
    g_clear_pointer(&self->steps, g_ptr_array_unref);
    g_clear_pointer(&self->pod_states, pod_self_pod_states_free);
    g_free(self);
}

void
pod_self_context_set_pod(PodSelfContext *self,
                         const gchar    *pod_name)
{
    g_return_if_fail(self != NULL);

    /* Bindings for one pod usually run back to back, so skip the churn
     * when nothing has actually changed. */
    if (g_strcmp0(self->pod_name, pod_name) == 0)
        return;

    g_free(self->pod_name);
    self->pod_name = g_strdup(pod_name);
}

const gchar *
pod_self_context_get_event_trace_id(PodSelfContext *self)
{
    g_return_val_if_fail(self != NULL, NULL);

    return self->trace_id;
}

void
pod_self_context_set_max_history(PodSelfContext *self,
                                 guint           max_history)
{
    g_return_if_fail(self != NULL);

    self->max_history = max_history;
}

/* --- Key/value stores --- */

/*
 * Resolve a store selector to the table it names. The pod store is looked
 * up through the current pod name every time rather than cached, because
 * a single chain can move between pods.
 */
static GHashTable *
context_store(PodSelfContext *self,
              PodSelfStore    store)
{
    PodSelfPodState *state;

    if (store == POD_SELF_STORE_CHAIN)
        return self->chain_store;

    state = pod_states_lookup(self->pod_states, self->pod_name);

    return state != NULL ? state->store : NULL;
}

const gchar *
pod_self_context_store_set(PodSelfContext *self,
                           PodSelfStore    store,
                           const gchar    *key,
                           const gchar    *value)
{
    GHashTable  *table;
    const gchar *existing;

    g_return_val_if_fail(self != NULL, NULL);
    g_return_val_if_fail(key != NULL, NULL);

    table = context_store(self, store);
    if (table == NULL)
        return NULL;

    /* g_hash_table_insert frees the value it displaces, so copy it before
     * overwriting. The copy is parked on the context and released by the
     * next set, which lets the caller read it without owning it. */
    g_clear_pointer(&self->last_previous, g_free);

    existing = g_hash_table_lookup(table, key);
    if (existing != NULL)
        self->last_previous = g_strdup(existing);

    g_hash_table_insert(table, g_strdup(key),
                        g_strdup(value != NULL ? value : ""));

    return self->last_previous;
}

const gchar *
pod_self_context_store_get(PodSelfContext *self,
                           PodSelfStore    store,
                           const gchar    *key)
{
    GHashTable *table;

    g_return_val_if_fail(self != NULL, NULL);
    g_return_val_if_fail(key != NULL, NULL);

    table = context_store(self, store);
    if (table == NULL)
        return NULL;

    return g_hash_table_lookup(table, key);
}

gboolean
pod_self_context_store_unset(PodSelfContext *self,
                             PodSelfStore    store,
                             const gchar    *key)
{
    GHashTable *table;

    g_return_val_if_fail(self != NULL, FALSE);
    g_return_val_if_fail(key != NULL, FALSE);

    table = context_store(self, store);
    if (table == NULL)
        return FALSE;

    return g_hash_table_remove(table, key);
}

guint
pod_self_context_store_clear(PodSelfContext *self,
                             PodSelfStore    store)
{
    GHashTable *table;
    guint       count;

    g_return_val_if_fail(self != NULL, 0);

    table = context_store(self, store);
    if (table == NULL)
        return 0;

    count = g_hash_table_size(table);
    g_hash_table_remove_all(table);

    return count;
}

static gint
compare_keys(gconstpointer a,
             gconstpointer b)
{
    return g_strcmp0(*(const gchar * const *)a, *(const gchar * const *)b);
}

gchar **
pod_self_context_store_keys(PodSelfContext *self,
                            PodSelfStore    store)
{
    GHashTable     *table;
    GPtrArray      *keys;
    GHashTableIter  iter;
    gpointer        key;

    g_return_val_if_fail(self != NULL, NULL);

    keys = g_ptr_array_new();

    table = context_store(self, store);
    if (table != NULL)
    {
        g_hash_table_iter_init(&iter, table);
        while (g_hash_table_iter_next(&iter, &key, NULL))
            g_ptr_array_add(keys, g_strdup((const gchar *)key));
    }

    /* Hash table order is arbitrary; sort so output is reproducible. */
    g_ptr_array_sort(keys, compare_keys);
    g_ptr_array_add(keys, NULL);

    return (gchar **)g_ptr_array_free(keys, FALSE);
}

/* --- Step history --- */

void
pod_self_context_record_step(PodSelfContext *self,
                             const gchar    *pod_name,
                             const gchar    *event_name,
                             const gchar    *module_name,
                             const gchar    *func_name,
                             gboolean        ok,
                             gint64          duration_us,
                             GVariant       *result)
{
    PodSelfStep *step;

    g_return_if_fail(self != NULL);

    self->step_count++;

    /* Past the cap the step is counted but not kept, so a long-running
     * chain reports honest numbers without growing without bound. */
    if (self->steps->len >= self->max_history)
        return;

    step = g_new0(PodSelfStep, 1);
    step->pod_name    = g_strdup(pod_name != NULL ? pod_name : "");
    step->event_name  = g_strdup(event_name != NULL ? event_name : "");
    step->module_name = g_strdup(module_name != NULL ? module_name : "");
    step->func_name   = g_strdup(func_name != NULL ? func_name : "");
    step->ok          = ok;
    step->duration_us = duration_us;

    if (result != NULL)
        step->result = g_variant_ref_sink(result);

    g_ptr_array_add(self->steps, step);
}

guint
pod_self_context_get_step_count(PodSelfContext *self)
{
    g_return_val_if_fail(self != NULL, 0);

    return self->step_count;
}

/*
 * Turn a negative index into a real one, counting back from the newest
 * step. Returns NULL when the index falls outside the retained history.
 */
static PodSelfStep *
step_at(PodSelfContext *self,
        gint            index)
{
    if (index < 0)
        index = (gint)self->steps->len + index;

    if (index < 0 || (guint)index >= self->steps->len)
        return NULL;

    return g_ptr_array_index(self->steps, (guint)index);
}

/*
 * Render a GVariant as a string the DSL can compare and interpolate.
 * Booleans become "true"/"false" so `where x == "true"` works, matching
 * what every event source emits.
 */
static gchar *
variant_to_display(GVariant *variant)
{
    if (variant == NULL)
        return g_strdup("");

    if (g_variant_is_of_type(variant, G_VARIANT_TYPE_STRING))
        return g_strdup(g_variant_get_string(variant, NULL));
    if (g_variant_is_of_type(variant, G_VARIANT_TYPE_BOOLEAN))
        return g_strdup(g_variant_get_boolean(variant) ? "true" : "false");
    if (g_variant_is_of_type(variant, G_VARIANT_TYPE_INT32))
        return g_strdup_printf("%d", g_variant_get_int32(variant));
    if (g_variant_is_of_type(variant, G_VARIANT_TYPE_UINT32))
        return g_strdup_printf("%u", g_variant_get_uint32(variant));
    if (g_variant_is_of_type(variant, G_VARIANT_TYPE_INT64))
        return g_strdup_printf("%" G_GINT64_FORMAT,
                               g_variant_get_int64(variant));
    if (g_variant_is_of_type(variant, G_VARIANT_TYPE_UINT64))
        return g_strdup_printf("%" G_GUINT64_FORMAT,
                               g_variant_get_uint64(variant));
    if (g_variant_is_of_type(variant, G_VARIANT_TYPE_DOUBLE))
        return g_strdup_printf("%g", g_variant_get_double(variant));

    return g_variant_print(variant, FALSE);
}

/*
 * Add a "{sv}" string member without leaking the transient buffer that
 * produced it. Used for every numeric field, since the DSL compares
 * everything as text.
 */
static void
add_owned_string(GVariantBuilder *builder,
                 const gchar     *name,
                 gchar           *value)
{
    g_variant_builder_add(builder, "{sv}", name,
                          pod_variant_new_string_lossy(value));
    g_free(value);
}

/*
 * Add a step's result to a JSON object as flat string members. Handler
 * results are a{sv} of scalars in practice, so flattening loses nothing
 * and keeps the output readable.
 */
static void
build_result_members(JsonBuilder *builder,
                     GVariant    *result)
{
    GVariantIter  iter;
    const gchar  *key;
    GVariant     *value;

    if (result == NULL ||
        !g_variant_is_of_type(result, G_VARIANT_TYPE("a{sv}")))
    {
        return;
    }

    g_variant_iter_init(&iter, result);
    while (g_variant_iter_next(&iter, "{&sv}", &key, &value))
    {
        gchar *str = variant_to_display(value);

        json_builder_set_member_name(builder, key);
        json_builder_add_string_value(builder, str);

        g_free(str);
        g_variant_unref(value);
    }
}

static void
build_step_object(JsonBuilder *builder,
                  PodSelfStep *step,
                  guint        index)
{
    json_builder_begin_object(builder);

    json_builder_set_member_name(builder, "index");
    json_builder_add_int_value(builder, (gint64)index);
    json_builder_set_member_name(builder, "pod");
    json_builder_add_string_value(builder, step->pod_name);
    json_builder_set_member_name(builder, "event");
    json_builder_add_string_value(builder, step->event_name);
    json_builder_set_member_name(builder, "module");
    json_builder_add_string_value(builder, step->module_name);
    json_builder_set_member_name(builder, "handler");
    json_builder_add_string_value(builder, step->func_name);
    json_builder_set_member_name(builder, "ok");
    json_builder_add_boolean_value(builder, step->ok);
    json_builder_set_member_name(builder, "duration_us");
    json_builder_add_int_value(builder, step->duration_us);

    json_builder_set_member_name(builder, "result");
    json_builder_begin_object(builder);
    build_result_members(builder, step->result);
    json_builder_end_object(builder);

    json_builder_end_object(builder);
}

/*
 * Serialise whatever the builder has accumulated. Shared by the history
 * and store dumps.
 */
static gchar *
builder_to_json(JsonBuilder *builder)
{
    g_autoptr(JsonGenerator) generator = NULL;
    g_autoptr(JsonNode)      root = NULL;

    root = json_builder_get_root(builder);
    generator = json_generator_new();
    json_generator_set_root(generator, root);

    return json_generator_to_data(generator, NULL);
}

gchar *
pod_self_context_build_history_json(PodSelfContext *self)
{
    g_autoptr(JsonBuilder) builder = NULL;
    guint                  i;

    g_return_val_if_fail(self != NULL, NULL);

    builder = json_builder_new();
    json_builder_begin_array(builder);

    for (i = 0; i < self->steps->len; i++)
        build_step_object(builder, g_ptr_array_index(self->steps, i), i);

    json_builder_end_array(builder);

    return builder_to_json(builder);
}

gchar *
pod_self_context_build_store_json(PodSelfContext *self,
                                  PodSelfStore    store)
{
    g_autoptr(JsonBuilder)  builder = NULL;
    g_auto(GStrv)           keys = NULL;
    guint                   i;

    g_return_val_if_fail(self != NULL, NULL);

    builder = json_builder_new();
    json_builder_begin_object(builder);

    keys = pod_self_context_store_keys(self, store);
    for (i = 0; keys != NULL && keys[i] != NULL; i++)
    {
        const gchar *value;

        value = pod_self_context_store_get(self, store, keys[i]);

        json_builder_set_member_name(builder, keys[i]);
        json_builder_add_string_value(builder,
                                      value != NULL ? value : "");
    }

    json_builder_end_object(builder);

    return builder_to_json(builder);
}

GVariant *
pod_self_context_build_step(PodSelfContext *self,
                            gint            index)
{
    GVariantBuilder  builder;
    PodSelfStep     *step;
    gint             resolved;

    g_return_val_if_fail(self != NULL, NULL);

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));

    step = step_at(self, index);
    resolved = index < 0 ? (gint)self->steps->len + index : index;

    add_owned_string(&builder, "index",
                     step != NULL ? g_strdup_printf("%d", resolved) : NULL);

    if (step == NULL)
    {
        g_variant_builder_add(&builder, "{sv}", "found",
                              g_variant_new_string("false"));
        return g_variant_builder_end(&builder);
    }

    g_variant_builder_add(&builder, "{sv}", "found",
                          g_variant_new_string("true"));
    g_variant_builder_add(&builder, "{sv}", "pod",
                          g_variant_new_string(step->pod_name));
    g_variant_builder_add(&builder, "{sv}", "event",
                          g_variant_new_string(step->event_name));
    g_variant_builder_add(&builder, "{sv}", "module",
                          g_variant_new_string(step->module_name));
    g_variant_builder_add(&builder, "{sv}", "handler",
                          g_variant_new_string(step->func_name));
    g_variant_builder_add(&builder, "{sv}", "ok",
                          g_variant_new_string(step->ok ? "true" : "false"));
    add_owned_string(&builder, "duration_us",
                     g_strdup_printf("%" G_GINT64_FORMAT,
                                     step->duration_us));

    /* The step's own result travels as a nested dict, so a caller can
     * reach a field of a much earlier handler with
     * {s->result[status_code]}. */
    {
        GVariantBuilder result_builder;

        g_variant_builder_init(&result_builder, G_VARIANT_TYPE("a{sv}"));

        if (step->result != NULL &&
            g_variant_is_of_type(step->result, G_VARIANT_TYPE("a{sv}")))
        {
            GVariantIter  iter;
            const gchar  *key;
            GVariant     *value;

            g_variant_iter_init(&iter, step->result);
            while (g_variant_iter_next(&iter, "{&sv}", &key, &value))
            {
                gchar *str = variant_to_display(value);

                g_variant_builder_add(&result_builder, "{sv}", key,
                                      pod_variant_new_string_lossy(str));
                g_free(str);
                g_variant_unref(value);
            }
        }

        g_variant_builder_add(&builder, "{sv}", "result",
                              g_variant_builder_end(&result_builder));
    }

    return g_variant_builder_end(&builder);
}

/* --- Scope integration --- */

/*
 * Build an a{sv} view of a store, for the nested {self->chain[key]} form
 * and for the flat self_chain / self_pod scope aliases.
 */
static GVariant *
build_store_dict(PodSelfContext *self,
                 PodSelfStore    store)
{
    GVariantBuilder  builder;
    GHashTable      *table;
    GHashTableIter   iter;
    gpointer         key;
    gpointer         value;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));

    table = context_store(self, store);
    if (table != NULL)
    {
        g_hash_table_iter_init(&iter, table);
        while (g_hash_table_iter_next(&iter, &key, &value))
        {
            g_variant_builder_add(&builder, "{@sv}",
                                  pod_variant_new_string_lossy(
                                      (const gchar *)key),
                                  pod_variant_new_string_lossy(
                                      (const gchar *)value));
        }
    }

    return g_variant_builder_end(&builder);
}

/*
 * The most recent step's result, flattened, so {self->last[field]} reads
 * the previous handler's output without naming it.
 */
static GVariant *
build_last_dict(PodSelfContext *self)
{
    GVariantBuilder  builder;
    PodSelfStep     *step;

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));

    step = step_at(self, -1);
    if (step != NULL && step->result != NULL &&
        g_variant_is_of_type(step->result, G_VARIANT_TYPE("a{sv}")))
    {
        GVariantIter  iter;
        const gchar  *key;
        GVariant     *value;

        g_variant_iter_init(&iter, step->result);
        while (g_variant_iter_next(&iter, "{&sv}", &key, &value))
        {
            gchar *str = variant_to_display(value);

            g_variant_builder_add(&builder, "{sv}", key,
                                  pod_variant_new_string_lossy(str));
            g_free(str);
            g_variant_unref(value);
        }
    }

    return g_variant_builder_end(&builder);
}

GVariant *
pod_self_context_build_info(PodSelfContext *self)
{
    GVariantBuilder  builder;
    PodSelfStep     *last;
    const gchar     *pod_name;
    const gchar     *pod_id;

    g_return_val_if_fail(self != NULL, NULL);

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));

    pod_name = self->pod_name != NULL ? self->pod_name : "";
    pod_id   = pod_self_pod_states_get_id(self->pod_states, self->pod_name);

    /* Identity of this event chain */
    g_variant_builder_add(&builder, "{sv}", "event_trace_id",
                          g_variant_new_string(self->trace_id));
    g_variant_builder_add(&builder, "{sv}", "event_name",
                          g_variant_new_string(self->event_name));
    g_variant_builder_add(&builder, "{sv}", "event_source",
                          g_variant_new_string(self->source_name));
    add_owned_string(&builder, "event_seq",
                     g_strdup_printf("%" G_GUINT64_FORMAT, self->event_seq));

    /* Identity of the pod whose binding is running */
    g_variant_builder_add(&builder, "{sv}", "pod_name",
                          g_variant_new_string(pod_name));
    g_variant_builder_add(&builder, "{sv}", "pod_id",
                          g_variant_new_string(pod_id != NULL ? pod_id : ""));

    /* Timing. elapsed_ms is recomputed on every scope sync, so it
     * advances as the chain runs rather than freezing at dispatch. */
    add_owned_string(&builder, "started_unix",
                     g_strdup_printf("%" G_GINT64_FORMAT,
                                     self->started_real));
    {
        g_autoptr(GDateTime) started = NULL;
        gchar               *iso;

        started = g_date_time_new_from_unix_utc(self->started_real);
        iso = started != NULL ? g_date_time_format_iso8601(started) : NULL;
        add_owned_string(&builder, "started_at", iso);
    }
    add_owned_string(&builder, "elapsed_ms",
                     g_strdup_printf("%" G_GINT64_FORMAT,
                                     (g_get_monotonic_time() -
                                      self->started_us) / 1000));

    /* Progress through the chain */
    add_owned_string(&builder, "step_count",
                     g_strdup_printf("%u", self->step_count));

    last = step_at(self, -1);
    if (last != NULL)
    {
        add_owned_string(&builder, "last_handler",
                         g_strdup_printf("%s->%s", last->module_name,
                                         last->func_name));
        g_variant_builder_add(&builder, "{sv}", "last_pod",
                              g_variant_new_string(last->pod_name));
        g_variant_builder_add(&builder, "{sv}", "last_event",
                              g_variant_new_string(last->event_name));
        g_variant_builder_add(&builder, "{sv}", "last_ok",
                              g_variant_new_string(last->ok ? "true"
                                                            : "false"));
        add_owned_string(&builder, "last_duration_us",
                         g_strdup_printf("%" G_GINT64_FORMAT,
                                         last->duration_us));
    }
    else
    {
        g_variant_builder_add(&builder, "{sv}", "last_handler",
                              g_variant_new_string(""));
        g_variant_builder_add(&builder, "{sv}", "last_pod",
                              g_variant_new_string(""));
        g_variant_builder_add(&builder, "{sv}", "last_event",
                              g_variant_new_string(""));
        g_variant_builder_add(&builder, "{sv}", "last_ok",
                              g_variant_new_string(""));
        g_variant_builder_add(&builder, "{sv}", "last_duration_us",
                              g_variant_new_string(""));
    }

    /* The process the engine is running in */
    add_owned_string(&builder, "pid", g_strdup_printf("%d", (gint)getpid()));
    g_variant_builder_add(&builder, "{sv}", "hostname",
                          g_variant_new_string(g_get_host_name()));

    /* Nested views: {self->chain[k]}, {self->pod[k]}, {self->last[k]} */
    g_variant_builder_add(&builder, "{sv}", "chain",
                          build_store_dict(self, POD_SELF_STORE_CHAIN));
    g_variant_builder_add(&builder, "{sv}", "pod",
                          build_store_dict(self, POD_SELF_STORE_POD));
    g_variant_builder_add(&builder, "{sv}", "last",
                          build_last_dict(self));

    return g_variant_builder_end(&builder);
}

void
pod_self_context_sync_scope(PodSelfContext *self,
                            GHashTable     *result_scope)
{
    g_return_if_fail(self != NULL);
    g_return_if_fail(result_scope != NULL);

    g_hash_table_insert(result_scope, g_strdup("self"),
                        g_variant_ref_sink(
                            pod_self_context_build_info(self)));

    /* Flat aliases. A `where` guard compares one name->property pair and
     * has no index operator, so {self->chain[k]} cannot appear in a
     * guard — these can. */
    g_hash_table_insert(result_scope, g_strdup("self_chain"),
                        g_variant_ref_sink(
                            build_store_dict(self, POD_SELF_STORE_CHAIN)));
    g_hash_table_insert(result_scope, g_strdup("self_pod"),
                        g_variant_ref_sink(
                            build_store_dict(self, POD_SELF_STORE_POD)));
}

/* --- The pseudo-module --- */

struct _PodSelfModule
{
    PodModule  parent_instance;

    GPtrArray *context_stack;  /* PodSelfContext*, innermost last */
    guint      max_history;
    gboolean   record_steps;
};

static void pod_self_module_event_handler_init(PodEventHandlerInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE(PodSelfModule, pod_self_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          pod_self_module_event_handler_init))

enum
{
    PROP_0,
    PROP_MAX_HISTORY,
    PROP_RECORD_STEPS,
    N_PROPS
};

static GParamSpec *self_properties[N_PROPS];

/* --- Context stack --- */

void
pod_self_module_push_context(PodSelfModule  *self,
                             PodSelfContext *context)
{
    g_return_if_fail(POD_IS_SELF_MODULE(self));
    g_return_if_fail(context != NULL);

    pod_self_context_set_max_history(context,
                                     self->record_steps ? self->max_history
                                                        : 0);

    g_ptr_array_add(self->context_stack, pod_self_context_ref(context));
}

void
pod_self_module_pop_context(PodSelfModule *self)
{
    g_return_if_fail(POD_IS_SELF_MODULE(self));

    if (self->context_stack->len == 0)
        return;

    g_ptr_array_remove_index(self->context_stack,
                             self->context_stack->len - 1);
}

PodSelfContext *
pod_self_module_get_context(PodSelfModule *self)
{
    g_return_val_if_fail(POD_IS_SELF_MODULE(self), NULL);

    if (self->context_stack->len == 0)
        return NULL;

    return g_ptr_array_index(self->context_stack,
                             self->context_stack->len - 1);
}

/* --- Handler implementation --- */

/*
 * Map the DSL's scope argument onto a store. An unrecognised value is a
 * typo that would otherwise write to the wrong lifespan and go unnoticed,
 * so it fails the call rather than guessing.
 */
static gboolean
parse_store(const gchar  *scope,
            PodSelfStore *out_store)
{
    if (scope == NULL || *scope == '\0' ||
        g_strcmp0(scope, "chain") == 0)
    {
        *out_store = POD_SELF_STORE_CHAIN;
        return TRUE;
    }

    if (g_strcmp0(scope, "pod") == 0)
    {
        *out_store = POD_SELF_STORE_POD;
        return TRUE;
    }

    g_warning("Podomation: self: unknown scope '%s' "
              "(expected \"chain\" or \"pod\")", scope);

    return FALSE;
}

static const gchar *
store_name(PodSelfStore store)
{
    return store == POD_SELF_STORE_POD ? "pod" : "chain";
}

static const gchar * const self_handlers[] = {
    "set", "get", "unset", "incr",
    "keys", "clear", "dump",
    "info", "history", "step",
    NULL
};

static const gchar *const *
pod_self_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;

    return self_handlers;
}

static const PodHandlerParamInfo set_params[] = {
    { "key",   "string", "Key to store the value under",             TRUE  },
    { "value", "string", "Value to store",                           TRUE  },
    { "scope", "string", "\"chain\" (default) or \"pod\"",           FALSE }
};

static const PodHandlerParamInfo get_params[] = {
    { "key",      "string", "Key to read",                           TRUE  },
    { "fallback", "string", "Value returned when the key is unset",  FALSE },
    { "scope",    "string", "\"chain\" (default) or \"pod\"",        FALSE }
};

static const PodHandlerParamInfo unset_params[] = {
    { "key",   "string", "Key to remove",                            TRUE  },
    { "scope", "string", "\"chain\" (default) or \"pod\"",           FALSE }
};

static const PodHandlerParamInfo incr_params[] = {
    { "key",   "string",  "Counter key",                             TRUE  },
    { "by",    "integer", "Amount to add (default 1, may be negative)", FALSE },
    { "scope", "string",  "\"chain\" (default) or \"pod\"",          FALSE }
};

static const PodHandlerParamInfo scope_only_params[] = {
    { "scope", "string", "\"chain\" (default) or \"pod\"",           FALSE }
};

static const PodHandlerParamInfo step_params[] = {
    { "index", "integer", "Step index; negative counts back from the newest", TRUE }
};

static const PodHandlerParamInfo *
pod_self_module_get_handler_params(PodEventHandler *handler,
                                   const gchar     *handler_name,
                                   guint           *n_params)
{
    (void)handler;

    if (g_strcmp0(handler_name, "set") == 0)
    {
        *n_params = G_N_ELEMENTS(set_params);
        return set_params;
    }
    if (g_strcmp0(handler_name, "get") == 0)
    {
        *n_params = G_N_ELEMENTS(get_params);
        return get_params;
    }
    if (g_strcmp0(handler_name, "unset") == 0)
    {
        *n_params = G_N_ELEMENTS(unset_params);
        return unset_params;
    }
    if (g_strcmp0(handler_name, "incr") == 0)
    {
        *n_params = G_N_ELEMENTS(incr_params);
        return incr_params;
    }
    if (g_strcmp0(handler_name, "keys") == 0 ||
        g_strcmp0(handler_name, "clear") == 0 ||
        g_strcmp0(handler_name, "dump") == 0)
    {
        *n_params = G_N_ELEMENTS(scope_only_params);
        return scope_only_params;
    }
    if (g_strcmp0(handler_name, "step") == 0)
    {
        *n_params = G_N_ELEMENTS(step_params);
        return step_params;
    }

    /* info and history take no arguments */
    *n_params = 0;

    return NULL;
}

static const PodHandlerReturnInfo set_returns[] = {
    { "key",      "string",  "The key that was written" },
    { "value",    "string",  "The value now stored" },
    { "previous", "string",  "The value that was replaced, or empty" },
    { "replaced", "boolean", "\"true\" if a previous value existed" },
    { "scope",    "string",  "The store that was written" }
};

static const PodHandlerReturnInfo get_returns[] = {
    { "key",   "string",  "The key that was read" },
    { "value", "string",  "The stored value, or the fallback" },
    { "found", "boolean", "\"true\" if the key was present" },
    { "scope", "string",  "The store that was read" }
};

static const PodHandlerReturnInfo unset_returns[] = {
    { "key",     "string",  "The key that was removed" },
    { "removed", "boolean", "\"true\" if the key was present" },
    { "scope",   "string",  "The store that was modified" }
};

static const PodHandlerReturnInfo incr_returns[] = {
    { "key",      "string", "The counter key" },
    { "value",    "string", "The new value" },
    { "previous", "string", "The value before the increment" },
    { "scope",    "string", "The store that was modified" }
};

static const PodHandlerReturnInfo keys_returns[] = {
    { "keys",  "string", "Comma-separated key names, sorted" },
    { "count", "string", "Number of keys" },
    { "scope", "string", "The store that was listed" }
};

static const PodHandlerReturnInfo clear_returns[] = {
    { "count", "string", "Number of entries removed" },
    { "scope", "string", "The store that was cleared" }
};

static const PodHandlerReturnInfo dump_returns[] = {
    { "json",  "string", "The store as a JSON object" },
    { "count", "string", "Number of entries" },
    { "scope", "string", "The store that was dumped" }
};

static const PodHandlerReturnInfo history_returns[] = {
    { "json",  "string", "Retained step history as a JSON array" },
    { "count", "string", "Number of steps completed in this chain" }
};

static const PodHandlerReturnInfo step_returns[] = {
    { "found",       "boolean", "\"true\" if the index is in range" },
    { "index",       "string",  "The resolved (non-negative) index" },
    { "pod",         "string",  "Pod the handler ran for" },
    { "event",       "string",  "Event that triggered it" },
    { "module",      "string",  "Handler's module" },
    { "handler",     "string",  "Handler function name" },
    { "ok",          "boolean", "\"true\" if the handler succeeded" },
    { "duration_us", "string",  "How long it took, in microseconds" },
    { "result",      "dict",    "The step's result, e.g. {s->result[field]}" }
};

static const PodHandlerReturnInfo info_returns[] = {
    { "event_trace_id",   "string", "Unique id for this event chain" },
    { "event_name",       "string", "Event that started the chain" },
    { "event_source",     "string", "Module that fired it" },
    { "event_seq",        "string", "Engine-wide event sequence number" },
    { "pod_name",         "string", "Pod whose binding is running" },
    { "pod_id",           "string", "Stable unique id for that pod" },
    { "started_at",       "string", "Chain start, ISO 8601 UTC" },
    { "started_unix",     "string", "Chain start, epoch seconds" },
    { "elapsed_ms",       "string", "Milliseconds since the chain began" },
    { "step_count",       "string", "Handler steps completed so far" },
    { "last_handler",     "string", "Previous step as module->function" },
    { "last_pod",         "string", "Pod of the previous step" },
    { "last_event",       "string", "Event of the previous step" },
    { "last_ok",          "boolean", "Whether the previous step succeeded" },
    { "last_duration_us", "string", "Previous step duration" },
    { "pid",              "string", "Engine process id" },
    { "hostname",         "string", "Host the engine runs on" },
    { "chain",            "dict",   "Chain store, e.g. {self->chain[key]}" },
    { "pod",              "dict",   "Pod store, e.g. {self->pod[key]}" },
    { "last",             "dict",   "Previous result, e.g. {self->last[field]}" }
};

static const PodHandlerReturnInfo *
pod_self_module_get_handler_return_fields(PodEventHandler *handler,
                                          const gchar     *handler_name,
                                          guint           *n_fields)
{
    (void)handler;

    if (g_strcmp0(handler_name, "set") == 0)
    {
        *n_fields = G_N_ELEMENTS(set_returns);
        return set_returns;
    }
    if (g_strcmp0(handler_name, "get") == 0)
    {
        *n_fields = G_N_ELEMENTS(get_returns);
        return get_returns;
    }
    if (g_strcmp0(handler_name, "unset") == 0)
    {
        *n_fields = G_N_ELEMENTS(unset_returns);
        return unset_returns;
    }
    if (g_strcmp0(handler_name, "incr") == 0)
    {
        *n_fields = G_N_ELEMENTS(incr_returns);
        return incr_returns;
    }
    if (g_strcmp0(handler_name, "keys") == 0)
    {
        *n_fields = G_N_ELEMENTS(keys_returns);
        return keys_returns;
    }
    if (g_strcmp0(handler_name, "clear") == 0)
    {
        *n_fields = G_N_ELEMENTS(clear_returns);
        return clear_returns;
    }
    if (g_strcmp0(handler_name, "dump") == 0)
    {
        *n_fields = G_N_ELEMENTS(dump_returns);
        return dump_returns;
    }
    if (g_strcmp0(handler_name, "history") == 0)
    {
        *n_fields = G_N_ELEMENTS(history_returns);
        return history_returns;
    }
    if (g_strcmp0(handler_name, "step") == 0)
    {
        *n_fields = G_N_ELEMENTS(step_returns);
        return step_returns;
    }
    if (g_strcmp0(handler_name, "info") == 0)
    {
        *n_fields = G_N_ELEMENTS(info_returns);
        return info_returns;
    }

    *n_fields = 0;

    return NULL;
}

/*
 * Store a plain string field. Handler results are all strings so the DSL
 * can compare them uniformly.
 */
static void
add_string_field(GVariantBuilder *builder,
                 const gchar     *name,
                 const gchar     *value)
{
    g_variant_builder_add(builder, "{sv}", name,
                          pod_variant_new_string_lossy(value));
}

gboolean
pod_self_module_invoke(PodSelfModule   *self,
                       PodSelfContext  *ctx,
                       const gchar     *event_name,
                       GVariant        *params,
                       GVariant       **result)
{
    GVariantBuilder  builder;
    PodSelfStore     store = POD_SELF_STORE_CHAIN;

    g_return_val_if_fail(POD_IS_SELF_MODULE(self), FALSE);

    if (ctx == NULL)
    {
        /* No chain is being dispatched. This happens when self is called
         * outside the engine — the language server instantiates modules
         * purely for introspection, for instance. */
        g_warning("Podomation: self->%s() called with no active event "
                  "chain", event_name != NULL ? event_name : "(null)");
        return FALSE;
    }

    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));

    if (g_strcmp0(event_name, "set") == 0)
    {
        const gchar *key;
        const gchar *value;
        const gchar *previous;

        key   = pod_params_get_string(params, "key", 0);
        value = pod_params_get_string_or(params, "value", 1, "");

        if (!parse_store(pod_params_get_string(params, "scope", 2), &store))
            goto fail;

        if (key == NULL || *key == '\0')
        {
            g_warning("Podomation: self->set() requires a key");
            goto fail;
        }

        previous = pod_self_context_store_set(ctx, store, key, value);

        add_string_field(&builder, "key", key);
        add_string_field(&builder, "value", value);
        add_string_field(&builder, "previous", previous);
        add_string_field(&builder, "replaced",
                         previous != NULL ? "true" : "false");
        add_string_field(&builder, "scope", store_name(store));
    }
    else if (g_strcmp0(event_name, "get") == 0)
    {
        const gchar *key;
        const gchar *fallback;
        const gchar *value;

        key      = pod_params_get_string(params, "key", 0);
        fallback = pod_params_get_string_or(params, "fallback", 1, "");

        if (!parse_store(pod_params_get_string(params, "scope", 2), &store))
            goto fail;

        if (key == NULL || *key == '\0')
        {
            g_warning("Podomation: self->get() requires a key");
            goto fail;
        }

        value = pod_self_context_store_get(ctx, store, key);

        add_string_field(&builder, "key", key);
        add_string_field(&builder, "value",
                         value != NULL ? value : fallback);
        add_string_field(&builder, "found",
                         value != NULL ? "true" : "false");
        add_string_field(&builder, "scope", store_name(store));
    }
    else if (g_strcmp0(event_name, "unset") == 0)
    {
        const gchar *key;
        gboolean     removed;

        key = pod_params_get_string(params, "key", 0);

        if (!parse_store(pod_params_get_string(params, "scope", 1), &store))
            goto fail;

        if (key == NULL || *key == '\0')
        {
            g_warning("Podomation: self->unset() requires a key");
            goto fail;
        }

        removed = pod_self_context_store_unset(ctx, store, key);

        add_string_field(&builder, "key", key);
        add_string_field(&builder, "removed", removed ? "true" : "false");
        add_string_field(&builder, "scope", store_name(store));
    }
    else if (g_strcmp0(event_name, "incr") == 0)
    {
        const gchar *key;
        const gchar *current;
        const gchar *previous;
        gint64       by;
        gint64       value;
        gchar       *value_str;

        key = pod_params_get_string(params, "key", 0);
        by  = pod_params_get_int64(params, "by", 1, 1);

        if (!parse_store(pod_params_get_string(params, "scope", 2), &store))
            goto fail;

        if (key == NULL || *key == '\0')
        {
            g_warning("Podomation: self->incr() requires a key");
            goto fail;
        }

        /* A missing or non-numeric value counts as zero, so a counter can
         * be incremented without being initialised first. */
        current = pod_self_context_store_get(ctx, store, key);
        value = (current != NULL ? g_ascii_strtoll(current, NULL, 10) : 0)
                + by;

        value_str = g_strdup_printf("%" G_GINT64_FORMAT, value);

        /* Take the old value from the setter's return, not from `current`:
         * the insert frees the string `current` pointed into. */
        previous = pod_self_context_store_set(ctx, store, key, value_str);

        add_string_field(&builder, "key", key);
        add_string_field(&builder, "value", value_str);
        add_string_field(&builder, "previous",
                         previous != NULL ? previous : "0");
        add_string_field(&builder, "scope", store_name(store));

        g_free(value_str);
    }
    else if (g_strcmp0(event_name, "keys") == 0)
    {
        g_auto(GStrv) keys = NULL;
        g_autofree gchar *joined = NULL;
        g_autofree gchar *count = NULL;

        if (!parse_store(pod_params_get_string(params, "scope", 0), &store))
            goto fail;

        keys   = pod_self_context_store_keys(ctx, store);
        joined = g_strjoinv(",", keys);
        count  = g_strdup_printf("%u", g_strv_length(keys));

        add_string_field(&builder, "keys", joined);
        add_string_field(&builder, "count", count);
        add_string_field(&builder, "scope", store_name(store));
    }
    else if (g_strcmp0(event_name, "clear") == 0)
    {
        g_autofree gchar *count = NULL;

        if (!parse_store(pod_params_get_string(params, "scope", 0), &store))
            goto fail;

        count = g_strdup_printf("%u",
                                pod_self_context_store_clear(ctx, store));

        add_string_field(&builder, "count", count);
        add_string_field(&builder, "scope", store_name(store));
    }
    else if (g_strcmp0(event_name, "dump") == 0)
    {
        g_autofree gchar *json = NULL;
        g_autofree gchar *count = NULL;
        g_auto(GStrv)     keys = NULL;

        if (!parse_store(pod_params_get_string(params, "scope", 0), &store))
            goto fail;

        json  = pod_self_context_build_store_json(ctx, store);
        keys  = pod_self_context_store_keys(ctx, store);
        count = g_strdup_printf("%u", g_strv_length(keys));

        add_string_field(&builder, "json", json);
        add_string_field(&builder, "count", count);
        add_string_field(&builder, "scope", store_name(store));
    }
    else if (g_strcmp0(event_name, "history") == 0)
    {
        g_autofree gchar *json = NULL;
        g_autofree gchar *count = NULL;

        json  = pod_self_context_build_history_json(ctx);
        count = g_strdup_printf("%u",
                                pod_self_context_get_step_count(ctx));

        add_string_field(&builder, "json", json);
        add_string_field(&builder, "count", count);
    }
    else if (g_strcmp0(event_name, "step") == 0)
    {
        gint64 index;

        index = pod_params_get_int64(params, "index", 0, -1);

        g_variant_builder_clear(&builder);

        if (result != NULL)
            *result = g_variant_ref_sink(
                pod_self_context_build_step(ctx, (gint)index));

        return TRUE;
    }
    else if (g_strcmp0(event_name, "info") == 0)
    {
        g_variant_builder_clear(&builder);

        if (result != NULL)
            *result = g_variant_ref_sink(
                pod_self_context_build_info(ctx));

        return TRUE;
    }
    else
    {
        g_warning("Podomation: self: unknown handler '%s'",
                  event_name != NULL ? event_name : "(null)");
        goto fail;
    }

    if (result != NULL)
        *result = g_variant_ref_sink(g_variant_builder_end(&builder));
    else
        g_variant_builder_clear(&builder);

    return TRUE;

fail:
    g_variant_builder_clear(&builder);

    return FALSE;
}

/*
 * The PodEventHandler entry point. The engine bypasses this in favour of
 * pod_self_module_invoke(), which is handed the right context explicitly;
 * this path serves everything else and falls back to the context stack.
 */
static gboolean
pod_self_module_handle_event(PodEventHandler  *handler,
                             const gchar      *event_name,
                             GVariant         *event_data,
                             GVariant         *params,
                             GVariant        **result)
{
    PodSelfModule *self = POD_SELF_MODULE(handler);

    (void)event_data;

    return pod_self_module_invoke(self,
                                  pod_self_module_get_context(self),
                                  event_name, params, result);
}

static void
pod_self_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event              = pod_self_module_handle_event;
    iface->get_supported_handlers    = pod_self_module_get_supported_handlers;
    iface->get_handler_params        = pod_self_module_get_handler_params;
    iface->get_handler_return_fields =
        pod_self_module_get_handler_return_fields;
}

/* --- PodModule vtable --- */

static const gchar *
pod_self_module_get_name(PodModule *module)
{
    (void)module;

    return "self";
}

static const gchar *
pod_self_module_get_description(PodModule *module)
{
    (void)module;

    return "Engine introspection and chain/pod scoped key-value stores";
}

static gboolean
pod_self_module_activate(PodModule *module)
{
    (void)module;

    /* Nothing to start: self is driven entirely by the engine's dispatch
     * loop, which pushes a context on every event. */
    return TRUE;
}

static void
pod_self_module_deactivate(PodModule *module)
{
    PodSelfModule *self = POD_SELF_MODULE(module);

    /* Any context still on the stack belongs to a chain that was cut
     * short, so drop them rather than leaking their references. */
    g_ptr_array_set_size(self->context_stack, 0);
}

static PodModule *
pod_self_module_create_instance(PodModule   *module,
                                const gchar *constructor_name,
                                GPtrArray   *constructor_args)
{
    (void)constructor_name;
    (void)constructor_args;

    /* self is a singleton by definition: a per-pod copy would have its
     * own empty stores, which is the opposite of what it is for. The
     * engine rejects `pod x = self->new()` before reaching here because
     * self is not an event source, but return the template regardless so
     * no caller ends up with a detached instance. */
    g_warning("Podomation: self cannot be declared as a pod; call it "
              "directly, e.g. \"=> self->set(...)\"");

    return g_object_ref(module);
}

static const gchar *
pod_self_module_get_help(PodModule *module)
{
    (void)module;

    return
"self — engine introspection and scoped key/value stores\n"
"\n"
"self is built into the engine rather than loaded from a shared object.\n"
"It is always available, needs no module path, and cannot be declared as\n"
"a pod. Call it directly on the right of '=>'.\n"
"\n"
"CONFIG\n"
"  modules:\n"
"    self:\n"
"      max_history: 512      # steps retained per event chain\n"
"      record_steps: true    # record handler steps at all\n"
"\n"
"  DSL form:\n"
"    self->config(max_history: 512, record_steps: true);\n"
"\n"
"CONSTRUCTOR\n"
"  None. self is a singleton; `pod x = self->new()` is rejected.\n"
"\n"
"EVENTS (source)\n"
"  None. self emits nothing; it only answers calls.\n"
"\n"
"NAMED ENTITIES\n"
"  Read through interpolation, no handler call needed:\n"
"    {self->event_trace_id}    unique id for this event chain\n"
"    {self->event_name}        event that started the chain\n"
"    {self->event_source}      module that fired it\n"
"    {self->event_seq}         engine-wide event sequence number\n"
"    {self->pod_name}          pod whose binding is running\n"
"    {self->pod_id}            stable unique id for that pod\n"
"    {self->started_at}        chain start, ISO 8601 UTC\n"
"    {self->started_unix}      chain start, epoch seconds\n"
"    {self->elapsed_ms}        milliseconds since the chain began\n"
"    {self->step_count}        handler steps completed so far\n"
"    {self->last_handler}      previous step as module->function\n"
"    {self->last_pod}          pod of the previous step\n"
"    {self->last_event}        event of the previous step\n"
"    {self->last_ok}           whether the previous step succeeded\n"
"    {self->last_duration_us}  previous step duration\n"
"    {self->pid}               engine process id\n"
"    {self->hostname}          host the engine runs on\n"
"\n"
"STORES\n"
"  Two key/value stores, distinguished by lifespan:\n"
"    chain  one event chain — every binding, pipe stage and block the\n"
"           event triggers shares it, then it is destroyed\n"
"    pod    the life of the pod — carries values from one event to the\n"
"           next; each pod has its own\n"
"\n"
"  Read them by interpolation:\n"
"    {self->chain[key]}   {self->pod[key]}   {self->last[field]}\n"
"\n"
"  Or through the flat aliases, which is what a 'where' guard needs\n"
"  because a guard compares one name->property pair and has no index\n"
"  operator:\n"
"    {self_chain->key}    {self_pod->key}\n"
"    where self_chain->stage == \"done\"\n"
"\n"
"HANDLERS\n"
"  set(key, value, scope)        store a value; scope defaults to \"chain\"\n"
"  get(key, fallback, scope)     read a value -> value, found\n"
"  unset(key, scope)             remove a key -> removed\n"
"  incr(key, by, scope)          add to a counter -> value, previous\n"
"  keys(scope)                   sorted key names -> keys, count\n"
"  clear(scope)                  empty a store -> count\n"
"  dump(scope)                   store as JSON -> json, count\n"
"  info()                        every named entity as a result\n"
"  history()                     chain step history as JSON -> json, count\n"
"  step(index)                   one step; negative counts from the newest\n"
"\n"
"EXAMPLES\n"
"  # Tag every log line with the chain's trace id\n"
"  pod t = timer->new(1000);\n"
"  t->on_tick => log->write_info(\"[{self->event_trace_id}] tick\");\n"
"\n"
"  # Hand a value from one binding to the next within the same event\n"
"  t->on_tick => self->set(key: \"stage\", value: \"fetched\");\n"
"  t->on_tick where self_chain->stage == \"fetched\"\n"
"      => log->write_info(\"stage is {self->chain[stage]}\");\n"
"\n"
"  # Remember something across events, per pod\n"
"  t->on_tick => self->incr(key: \"ticks\", scope: \"pod\");\n"
"  t->on_tick => log->write_info(\"tick {self->pod[ticks]}\");\n"
"\n"
"  # Reach a previous handler's output, n8n style\n"
"  res page := t->on_tick => network->http_get(\"https://example.com/\");\n"
"  t->on_tick => log->write_info(\"status {self->last[status_code]}\");\n"
"\n"
"NOTES\n"
"  - The chain store is destroyed when the chain ends. Use scope \"pod\"\n"
"    for anything that must outlive a single event.\n"
"  - Each pod gets its own pod store; pod A cannot read pod B's.\n"
"  - Direct handler calls inside an inline '=> parallel { }' block have\n"
"    no pod of their own and share one unbound pod store.\n"
"  - Values are strings. Everything reaching a handler from the DSL is\n"
"    already a string, so nothing richer would survive the round trip.\n"
"  - Step history is capped by max_history; step_count keeps counting\n"
"    past the cap so the number stays honest.\n";
}

static const gchar *
pod_self_module_get_config_example(PodModule *module)
{
    (void)module;

    return
"  self:\n"
"    max_history: 512\n"
"    record_steps: true\n";
}

/* --- GObject --- */

static void
pod_self_module_get_property(GObject    *object,
                             guint       prop_id,
                             GValue     *value,
                             GParamSpec *pspec)
{
    PodSelfModule *self = POD_SELF_MODULE(object);

    switch (prop_id)
    {
    case PROP_MAX_HISTORY:
        g_value_set_uint(value, self->max_history);
        break;
    case PROP_RECORD_STEPS:
        g_value_set_boolean(value, self->record_steps);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_self_module_set_property(GObject      *object,
                             guint         prop_id,
                             const GValue *value,
                             GParamSpec   *pspec)
{
    PodSelfModule *self = POD_SELF_MODULE(object);

    switch (prop_id)
    {
    case PROP_MAX_HISTORY:
        self->max_history = g_value_get_uint(value);
        break;
    case PROP_RECORD_STEPS:
        self->record_steps = g_value_get_boolean(value);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_self_module_dispose(GObject *object)
{
    PodSelfModule *self = POD_SELF_MODULE(object);

    g_clear_pointer(&self->context_stack, g_ptr_array_unref);

    G_OBJECT_CLASS(pod_self_module_parent_class)->dispose(object);
}

static void
pod_self_module_class_init(PodSelfModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->get_property = pod_self_module_get_property;
    object_class->set_property = pod_self_module_set_property;
    object_class->dispose      = pod_self_module_dispose;

    module_class->get_name           = pod_self_module_get_name;
    module_class->get_description    = pod_self_module_get_description;
    module_class->activate           = pod_self_module_activate;
    module_class->deactivate         = pod_self_module_deactivate;
    module_class->create_instance    = pod_self_module_create_instance;
    module_class->get_help           = pod_self_module_get_help;
    module_class->get_config_example = pod_self_module_get_config_example;

    self_properties[PROP_MAX_HISTORY] =
        g_param_spec_uint("max-history", "Max history",
                          "Handler steps retained per event chain",
                          0, G_MAXUINT, POD_SELF_DEFAULT_MAX_HISTORY,
                          G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

    self_properties[PROP_RECORD_STEPS] =
        g_param_spec_boolean("record-steps", "Record steps",
                             "Record completed handler steps in the chain "
                             "history",
                             TRUE,
                             G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);

    g_object_class_install_properties(object_class, N_PROPS, self_properties);
}

static void
pod_self_module_init(PodSelfModule *self)
{
    self->context_stack = g_ptr_array_new_with_free_func(
        (GDestroyNotify)pod_self_context_unref);
    self->max_history   = POD_SELF_DEFAULT_MAX_HISTORY;
    self->record_steps  = TRUE;
}

PodSelfModule *
pod_self_module_new(void)
{
    return g_object_new(POD_TYPE_SELF_MODULE, NULL);
}
