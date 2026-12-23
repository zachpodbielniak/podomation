/*
 * pod-binding.c - Event-to-handler connection for podomation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */


#include "pod-binding.h"
#include "module/pod-module.h"
#include "dsl/pod-dsl-parser.h"

/**
 * SECTION:pod-binding
 * @title: PodBinding
 * @short_description: Event-to-handler connection
 *
 * A #PodBinding connects a named event to a specific handler module and
 * function. Bindings are attached to a #PodPod and evaluated by the
 * engine when a matching event is fired by the pod's source module.
 *
 * The binding stores the handler module name and function name as strings
 * for late resolution. Once the engine resolves modules, the actual
 * #PodModule instance is set via pod_binding_set_handler().
 */

struct _PodBinding
{
    GObject          parent_instance;

    gchar           *event_name;
    gchar           *handler_module_name;
    gchar           *handler_func_name;
    GPtrArray       *handler_args;    /* GPtrArray of gchar* */
    GHashTable      *handler_kwargs;  /* gchar* → GVariant*, nullable */
    gchar           *result_name;     /* NULL if no result capture */
    PodModule       *handler;         /* weak ref to handler module instance */
    PodDslCondNode  *guard;           /* NULL if no where clause */
    gboolean         persistent;      /* TRUE if binding is persistent */
    gboolean         trace;           /* TRUE = force per-binding tracing */
    GPtrArray       *pipe_stages;    /* GPtrArray of PodBinding* (nullable) */
};

G_DEFINE_FINAL_TYPE(PodBinding, pod_binding, G_TYPE_OBJECT)

/* --- GObject overrides --- */

static void
pod_binding_dispose(GObject *object)
{
    PodBinding *self = POD_BINDING(object);

    if (self->handler != NULL)
    {
        g_object_remove_weak_pointer(G_OBJECT(self->handler),
                                     (gpointer *)&self->handler);
        self->handler = NULL;
    }

    g_clear_pointer(&self->handler_args, g_ptr_array_unref);
    g_clear_pointer(&self->handler_kwargs, g_hash_table_unref);
    g_clear_pointer(&self->pipe_stages, g_ptr_array_unref);

    if (self->guard != NULL)
    {
        pod_dsl_cond_node_free(self->guard);
        self->guard = NULL;
    }

    G_OBJECT_CLASS(pod_binding_parent_class)->dispose(object);
}

static void
pod_binding_finalize(GObject *object)
{
    PodBinding *self = POD_BINDING(object);

    g_free(self->event_name);
    g_free(self->handler_module_name);
    g_free(self->handler_func_name);
    g_free(self->result_name);

    G_OBJECT_CLASS(pod_binding_parent_class)->finalize(object);
}

/* --- Class and instance init --- */

static void
pod_binding_class_init(PodBindingClass *klass)
{
    GObjectClass *object_class = G_OBJECT_CLASS(klass);

    object_class->dispose  = pod_binding_dispose;
    object_class->finalize = pod_binding_finalize;
}

static void
pod_binding_init(PodBinding *self)
{
    self->event_name          = NULL;
    self->handler_module_name = NULL;
    self->handler_func_name   = NULL;
    self->handler_args        = NULL;
    self->handler_kwargs      = NULL;
    self->result_name         = NULL;
    self->handler             = NULL;
    self->guard               = NULL;
    self->persistent          = FALSE;
    self->trace               = FALSE;
    self->pipe_stages         = NULL;
}

/* --- Public API --- */

PodBinding *
pod_binding_new(const gchar *event_name,
                const gchar *handler_module_name,
                const gchar *handler_func_name,
                GPtrArray   *handler_args)
{
    PodBinding *self;

    g_return_val_if_fail(event_name != NULL, NULL);
    g_return_val_if_fail(handler_module_name != NULL, NULL);
    g_return_val_if_fail(handler_func_name != NULL, NULL);

    self = g_object_new(POD_TYPE_BINDING, NULL);

    self->event_name          = g_strdup(event_name);
    self->handler_module_name = g_strdup(handler_module_name);
    self->handler_func_name   = g_strdup(handler_func_name);

    if (handler_args != NULL)
    {
        guint i;

        self->handler_args = g_ptr_array_new_with_free_func(g_free);
        for (i = 0; i < handler_args->len; i++)
        {
            g_ptr_array_add(self->handler_args,
                            g_strdup(g_ptr_array_index(handler_args, i)));
        }
    }

    return self;
}

const gchar *
pod_binding_get_event_name(PodBinding *self)
{
    g_return_val_if_fail(POD_IS_BINDING(self), NULL);
    return self->event_name;
}

const gchar *
pod_binding_get_handler_module_name(PodBinding *self)
{
    g_return_val_if_fail(POD_IS_BINDING(self), NULL);
    return self->handler_module_name;
}

const gchar *
pod_binding_get_handler_func_name(PodBinding *self)
{
    g_return_val_if_fail(POD_IS_BINDING(self), NULL);
    return self->handler_func_name;
}

GPtrArray *
pod_binding_get_handler_args(PodBinding *self)
{
    g_return_val_if_fail(POD_IS_BINDING(self), NULL);
    return self->handler_args;
}

void
pod_binding_set_result_name(PodBinding  *self,
                             const gchar *name)
{
    g_return_if_fail(POD_IS_BINDING(self));

    g_free(self->result_name);
    self->result_name = g_strdup(name);
}

const gchar *
pod_binding_get_result_name(PodBinding *self)
{
    g_return_val_if_fail(POD_IS_BINDING(self), NULL);
    return self->result_name;
}

void
pod_binding_set_handler(PodBinding *self,
                        PodModule  *handler)
{
    g_return_if_fail(POD_IS_BINDING(self));

    if (self->handler == handler)
        return;

    if (self->handler != NULL)
    {
        g_object_remove_weak_pointer(G_OBJECT(self->handler),
                                     (gpointer *)&self->handler);
    }

    self->handler = handler;

    if (self->handler != NULL)
    {
        g_object_add_weak_pointer(G_OBJECT(self->handler),
                                  (gpointer *)&self->handler);
    }
}

PodModule *
pod_binding_get_handler(PodBinding *self)
{
    g_return_val_if_fail(POD_IS_BINDING(self), NULL);
    return self->handler;
}

void
pod_binding_set_guard(PodBinding *self,
                      gpointer    guard)
{
    PodDslCondNode *leaf = NULL;

    g_return_if_fail(POD_IS_BINDING(self));

    if (guard != NULL)
    {
        leaf = g_new0(PodDslCondNode, 1);
        leaf->kind = POD_DSL_COND_LEAF;
        leaf->leaf = (PodDslCondition *)guard;
    }

    pod_binding_set_guard_expr(self, leaf);
}

void
pod_binding_set_guard_expr(PodBinding *self,
                           gpointer    expr)
{
    g_return_if_fail(POD_IS_BINDING(self));

    if (self->guard == expr)
        return;

    pod_dsl_cond_node_free(self->guard);
    self->guard = (PodDslCondNode *)expr;
}

gpointer
pod_binding_get_guard(PodBinding *self)
{
    g_return_val_if_fail(POD_IS_BINDING(self), NULL);

    if (self->guard == NULL || self->guard->kind != POD_DSL_COND_LEAF)
        return NULL;
    return self->guard->leaf;
}

gpointer
pod_binding_get_guard_expr(PodBinding *self)
{
    g_return_val_if_fail(POD_IS_BINDING(self), NULL);
    return self->guard;
}

void
pod_binding_set_persistent(PodBinding *self,
                           gboolean    persistent)
{
    g_return_if_fail(POD_IS_BINDING(self));
    self->persistent = persistent;
}

gboolean
pod_binding_get_persistent(PodBinding *self)
{
    g_return_val_if_fail(POD_IS_BINDING(self), FALSE);
    return self->persistent;
}

void
pod_binding_set_trace(PodBinding *self,
                      gboolean    trace)
{
    g_return_if_fail(POD_IS_BINDING(self));
    self->trace = trace;
}

gboolean
pod_binding_get_trace(PodBinding *self)
{
    g_return_val_if_fail(POD_IS_BINDING(self), FALSE);
    return self->trace;
}

void
pod_binding_set_pipe_stages(PodBinding *self,
                            GPtrArray  *stages)
{
    g_return_if_fail(POD_IS_BINDING(self));

    g_clear_pointer(&self->pipe_stages, g_ptr_array_unref);
    if (stages != NULL)
        self->pipe_stages = g_ptr_array_ref(stages);
}

GPtrArray *
pod_binding_get_pipe_stages(PodBinding *self)
{
    g_return_val_if_fail(POD_IS_BINDING(self), NULL);
    return self->pipe_stages;
}

void
pod_binding_set_handler_kwargs(PodBinding *self,
                               GHashTable *kwargs)
{
    g_return_if_fail(POD_IS_BINDING(self));

    g_clear_pointer(&self->handler_kwargs, g_hash_table_unref);
    if (kwargs != NULL)
        self->handler_kwargs = g_hash_table_ref(kwargs);
}

GHashTable *
pod_binding_get_handler_kwargs(PodBinding *self)
{
    g_return_val_if_fail(POD_IS_BINDING(self), NULL);
    return self->handler_kwargs;
}
