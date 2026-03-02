/*
 * pod-pod.c - A named automation unit for podomation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */


#include "pod-pod.h"
#include "pod-binding.h"
#include "module/pod-module.h"

/**
 * SECTION:pod-pod
 * @title: PodPod
 * @short_description: A named automation unit
 *
 * A #PodPod is the core unit of automation in podomation. Each pod is
 * declared in the DSL and binds a source module (which produces events)
 * to one or more handler modules via #PodBinding objects.
 *
 * The pod stores the source module name, constructor name, and constructor
 * arguments as strings for late resolution. Once the engine resolves
 * modules, the actual #PodModule instance is set via pod_pod_set_source().
 */

struct _PodPod
{
    GObject    parent_instance;

    gchar     *name;
    gchar     *source_module_name;
    gchar     *constructor_name;
    GPtrArray *constructor_args;    /* GPtrArray of gchar* */
    GPtrArray *bindings;            /* GPtrArray of PodBinding* */
    GPtrArray *statements;          /* GPtrArray of PodDslStatement* (nullable) */
    PodModule *source;              /* weak ref to source module instance */
};

G_DEFINE_FINAL_TYPE(PodPod, pod_pod, G_TYPE_OBJECT)

enum
{
    PROP_0,
    PROP_NAME,
    N_PROPERTIES
};

static GParamSpec *pod_properties[N_PROPERTIES] = { NULL };

/* --- GObject overrides --- */

static void
pod_pod_get_property(GObject    *object,
                     guint       prop_id,
                     GValue     *value,
                     GParamSpec *pspec)
{
    PodPod *self = POD_POD(object);

    switch (prop_id)
    {
    case PROP_NAME:
        g_value_set_string(value, self->name);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_pod_set_property(GObject      *object,
                     guint         prop_id,
                     const GValue *value,
                     GParamSpec   *pspec)
{
    PodPod *self = POD_POD(object);

    switch (prop_id)
    {
    case PROP_NAME:
        g_free(self->name);
        self->name = g_value_dup_string(value);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_pod_dispose(GObject *object)
{
    PodPod *self = POD_POD(object);

    if (self->source != NULL)
    {
        g_object_remove_weak_pointer(G_OBJECT(self->source),
                                     (gpointer *)&self->source);
        self->source = NULL;
    }

    g_clear_pointer(&self->bindings, g_ptr_array_unref);
    g_clear_pointer(&self->statements, g_ptr_array_unref);
    g_clear_pointer(&self->constructor_args, g_ptr_array_unref);

    G_OBJECT_CLASS(pod_pod_parent_class)->dispose(object);
}

static void
pod_pod_finalize(GObject *object)
{
    PodPod *self = POD_POD(object);

    g_free(self->name);
    g_free(self->source_module_name);
    g_free(self->constructor_name);

    G_OBJECT_CLASS(pod_pod_parent_class)->finalize(object);
}

/* --- Class and instance init --- */

static void
pod_pod_class_init(PodPodClass *klass)
{
    GObjectClass *object_class = G_OBJECT_CLASS(klass);

    object_class->get_property = pod_pod_get_property;
    object_class->set_property = pod_pod_set_property;
    object_class->dispose      = pod_pod_dispose;
    object_class->finalize     = pod_pod_finalize;

    /**
     * PodPod:name:
     *
     * The unique name of this pod, as declared in the DSL.
     * This property is construct-only.
     */
    pod_properties[PROP_NAME] =
        g_param_spec_string("name",
                            "Name",
                            "The unique name of this pod",
                            NULL,
                            G_PARAM_READWRITE |
                            G_PARAM_CONSTRUCT_ONLY |
                            G_PARAM_STATIC_STRINGS);

    g_object_class_install_properties(object_class, N_PROPERTIES,
                                      pod_properties);
}

static void
pod_pod_init(PodPod *self)
{
    self->name               = NULL;
    self->source_module_name = NULL;
    self->constructor_name   = NULL;
    self->constructor_args   = NULL;
    self->bindings           = g_ptr_array_new_with_free_func(g_object_unref);
    self->statements         = NULL;
    self->source             = NULL;
}

/* --- Public API --- */

PodPod *
pod_pod_new(const gchar *name,
            const gchar *source_module_name,
            const gchar *constructor_name,
            GPtrArray   *constructor_args)
{
    PodPod *self;

    g_return_val_if_fail(name != NULL, NULL);
    g_return_val_if_fail(source_module_name != NULL, NULL);
    g_return_val_if_fail(constructor_name != NULL, NULL);

    self = g_object_new(POD_TYPE_POD,
                        "name", name,
                        NULL);

    self->source_module_name = g_strdup(source_module_name);
    self->constructor_name   = g_strdup(constructor_name);

    if (constructor_args != NULL)
    {
        guint i;

        self->constructor_args = g_ptr_array_new_with_free_func(g_free);
        for (i = 0; i < constructor_args->len; i++)
        {
            g_ptr_array_add(self->constructor_args,
                            g_strdup(g_ptr_array_index(constructor_args, i)));
        }
    }

    return self;
}

const gchar *
pod_pod_get_name(PodPod *self)
{
    g_return_val_if_fail(POD_IS_POD(self), NULL);
    return self->name;
}

const gchar *
pod_pod_get_source_module_name(PodPod *self)
{
    g_return_val_if_fail(POD_IS_POD(self), NULL);
    return self->source_module_name;
}

const gchar *
pod_pod_get_constructor_name(PodPod *self)
{
    g_return_val_if_fail(POD_IS_POD(self), NULL);
    return self->constructor_name;
}

GPtrArray *
pod_pod_get_constructor_args(PodPod *self)
{
    g_return_val_if_fail(POD_IS_POD(self), NULL);
    return self->constructor_args;
}

void
pod_pod_add_binding(PodPod     *self,
                    PodBinding *binding)
{
    g_return_if_fail(POD_IS_POD(self));
    g_return_if_fail(POD_IS_BINDING(binding));

    g_ptr_array_add(self->bindings, g_object_ref(binding));
}

GPtrArray *
pod_pod_get_bindings(PodPod *self)
{
    g_return_val_if_fail(POD_IS_POD(self), NULL);
    return self->bindings;
}

void
pod_pod_set_statements(PodPod    *self,
                       GPtrArray *statements)
{
    g_return_if_fail(POD_IS_POD(self));

    if (self->statements == statements)
        return;

    g_clear_pointer(&self->statements, g_ptr_array_unref);

    if (statements != NULL)
        self->statements = g_ptr_array_ref(statements);
}

GPtrArray *
pod_pod_get_statements(PodPod *self)
{
    g_return_val_if_fail(POD_IS_POD(self), NULL);
    return self->statements;
}

void
pod_pod_set_source(PodPod    *self,
                   PodModule *source)
{
    g_return_if_fail(POD_IS_POD(self));

    if (self->source == source)
        return;

    if (self->source != NULL)
    {
        g_object_remove_weak_pointer(G_OBJECT(self->source),
                                     (gpointer *)&self->source);
    }

    self->source = source;

    if (self->source != NULL)
    {
        g_object_add_weak_pointer(G_OBJECT(self->source),
                                  (gpointer *)&self->source);
    }
}

PodModule *
pod_pod_get_source(PodPod *self)
{
    g_return_val_if_fail(POD_IS_POD(self), NULL);
    return self->source;
}
