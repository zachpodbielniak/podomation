/*
 * pod-module.c - Abstract base class for podomation modules
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */


#include "pod-module.h"

/**
 * SECTION:pod-module
 * @title: PodModule
 * @short_description: Abstract base class for podomation modules
 *
 * #PodModule is the abstract base type from which all podomation modules
 * derive. It provides the common lifecycle API (activate, deactivate,
 * configure) and a priority value used to control activation order.
 *
 * Concrete modules subclass #PodModule and override the virtual methods
 * defined in #PodModuleClass. They may also implement one or more
 * interfaces (#PodEventSource, #PodEventHandler, #PodLifecycleHook)
 * to participate in the event pipeline.
 */

typedef struct _PodModulePrivate PodModulePrivate;

struct _PodModulePrivate
{
    gint     priority;
    gboolean active;
    gboolean configured;
};

G_DEFINE_ABSTRACT_TYPE_WITH_PRIVATE(PodModule, pod_module, G_TYPE_OBJECT)

enum
{
    PROP_0,
    PROP_PRIORITY,
    PROP_ACTIVE,
    N_PROPERTIES
};

static GParamSpec *properties[N_PROPERTIES] = { NULL };

/* --- Default virtual method implementations --- */

static gboolean
pod_module_real_activate(PodModule *self)
{
    (void)self;
    return FALSE;
}

static void
pod_module_real_deactivate(PodModule *self)
{
    (void)self;
}

static const gchar *
pod_module_real_get_name(PodModule *self)
{
    (void)self;
    return NULL;
}

static const gchar *
pod_module_real_get_description(PodModule *self)
{
    (void)self;
    return NULL;
}

static void
pod_module_real_configure(PodModule *self,
                          gpointer   config)
{
    (void)self;
    (void)config;
}

static PodModule *
pod_module_real_create_instance(PodModule   *self,
                                const gchar *constructor_name,
                                GPtrArray   *constructor_args)
{
    (void)constructor_name;
    (void)constructor_args;

    /* Default: create a fresh instance of the same concrete type */
    return g_object_new(G_OBJECT_TYPE(self), NULL);
}

static const gchar *const *
pod_module_real_get_dependencies(PodModule *self)
{
    (void)self;
    return NULL;
}

static const gchar *
pod_module_real_get_config_example(PodModule *self)
{
    (void)self;
    return NULL;
}

static const gchar *
pod_module_real_get_help(PodModule *self)
{
    (void)self;
    return NULL;
}

/* --- GObject overrides --- */

static void
pod_module_get_property(GObject    *object,
                        guint       prop_id,
                        GValue     *value,
                        GParamSpec *pspec)
{
    PodModule        *self = POD_MODULE(object);
    PodModulePrivate *priv = pod_module_get_instance_private(self);

    switch (prop_id)
    {
    case PROP_PRIORITY:
        g_value_set_int(value, priv->priority);
        break;
    case PROP_ACTIVE:
        g_value_set_boolean(value, priv->active);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_module_set_property(GObject      *object,
                        guint         prop_id,
                        const GValue *value,
                        GParamSpec   *pspec)
{
    PodModule        *self = POD_MODULE(object);
    PodModulePrivate *priv = pod_module_get_instance_private(self);

    switch (prop_id)
    {
    case PROP_PRIORITY:
        priv->priority = g_value_get_int(value);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_module_dispose(GObject *object)
{
    PodModule        *self = POD_MODULE(object);
    PodModulePrivate *priv = pod_module_get_instance_private(self);

    if (priv->active)
    {
        pod_module_deactivate(self);
    }

    G_OBJECT_CLASS(pod_module_parent_class)->dispose(object);
}

/* --- Class and instance init --- */

static void
pod_module_class_init(PodModuleClass *klass)
{
    GObjectClass *object_class = G_OBJECT_CLASS(klass);

    object_class->get_property = pod_module_get_property;
    object_class->set_property = pod_module_set_property;
    object_class->dispose      = pod_module_dispose;

    klass->activate         = pod_module_real_activate;
    klass->deactivate       = pod_module_real_deactivate;
    klass->get_name         = pod_module_real_get_name;
    klass->get_description  = pod_module_real_get_description;
    klass->configure        = pod_module_real_configure;
    klass->create_instance    = pod_module_real_create_instance;
    klass->get_dependencies   = pod_module_real_get_dependencies;
    klass->get_config_example = pod_module_real_get_config_example;
    klass->get_help           = pod_module_real_get_help;

    /**
     * PodModule:priority:
     *
     * The activation priority of this module. Modules with higher
     * priority values are activated first.
     */
    properties[PROP_PRIORITY] =
        g_param_spec_int("priority",
                         "Priority",
                         "Module activation priority",
                         G_MININT, G_MAXINT, 0,
                         G_PARAM_READWRITE |
                         G_PARAM_CONSTRUCT |
                         G_PARAM_STATIC_STRINGS);

    /**
     * PodModule:active:
     *
     * Whether this module is currently active.
     */
    properties[PROP_ACTIVE] =
        g_param_spec_boolean("active",
                             "Active",
                             "Whether the module is active",
                             FALSE,
                             G_PARAM_READABLE |
                             G_PARAM_STATIC_STRINGS);

    g_object_class_install_properties(object_class, N_PROPERTIES, properties);
}

static void
pod_module_init(PodModule *self)
{
    PodModulePrivate *priv = pod_module_get_instance_private(self);

    priv->priority   = 0;
    priv->active     = FALSE;
    priv->configured = FALSE;
}

/* --- Public API --- */

gboolean
pod_module_activate(PodModule *self)
{
    PodModulePrivate *priv;
    PodModuleClass   *klass;
    gboolean          result;

    g_return_val_if_fail(POD_IS_MODULE(self), FALSE);

    priv = pod_module_get_instance_private(self);

    if (priv->active)
        return TRUE;

    klass  = POD_MODULE_GET_CLASS(self);
    result = klass->activate(self);

    if (result)
    {
        priv->active = TRUE;
        g_object_notify_by_pspec(G_OBJECT(self), properties[PROP_ACTIVE]);
    }

    return result;
}

void
pod_module_deactivate(PodModule *self)
{
    PodModulePrivate *priv;
    PodModuleClass   *klass;

    g_return_if_fail(POD_IS_MODULE(self));

    priv = pod_module_get_instance_private(self);

    if (!priv->active)
        return;

    klass = POD_MODULE_GET_CLASS(self);
    klass->deactivate(self);

    priv->active = FALSE;
    g_object_notify_by_pspec(G_OBJECT(self), properties[PROP_ACTIVE]);
}

const gchar *
pod_module_get_name(PodModule *self)
{
    g_return_val_if_fail(POD_IS_MODULE(self), NULL);

    return POD_MODULE_GET_CLASS(self)->get_name(self);
}

const gchar *
pod_module_get_description(PodModule *self)
{
    g_return_val_if_fail(POD_IS_MODULE(self), NULL);

    return POD_MODULE_GET_CLASS(self)->get_description(self);
}

void
pod_module_configure(PodModule *self,
                     gpointer   config)
{
    PodModulePrivate *priv;

    g_return_if_fail(POD_IS_MODULE(self));

    priv = pod_module_get_instance_private(self);

    POD_MODULE_GET_CLASS(self)->configure(self, config);
    priv->configured = TRUE;
}

gint
pod_module_get_priority(PodModule *self)
{
    PodModulePrivate *priv;

    g_return_val_if_fail(POD_IS_MODULE(self), 0);

    priv = pod_module_get_instance_private(self);
    return priv->priority;
}

void
pod_module_set_priority(PodModule *self,
                        gint       priority)
{
    PodModulePrivate *priv;

    g_return_if_fail(POD_IS_MODULE(self));

    priv = pod_module_get_instance_private(self);

    if (priv->priority != priority)
    {
        priv->priority = priority;
        g_object_notify_by_pspec(G_OBJECT(self), properties[PROP_PRIORITY]);
    }
}

gboolean
pod_module_is_active(PodModule *self)
{
    PodModulePrivate *priv;

    g_return_val_if_fail(POD_IS_MODULE(self), FALSE);

    priv = pod_module_get_instance_private(self);
    return priv->active;
}

PodModule *
pod_module_create_instance(PodModule   *self,
                           const gchar *constructor_name,
                           GPtrArray   *constructor_args)
{
    g_return_val_if_fail(POD_IS_MODULE(self), NULL);

    return POD_MODULE_GET_CLASS(self)->create_instance(self,
                                                       constructor_name,
                                                       constructor_args);
}

void
pod_module_inherit_config(PodModule *dst,
                          PodModule *src)
{
    GParamSpec **specs;
    guint        n_specs = 0;
    guint        i;

    g_return_if_fail(POD_IS_MODULE(dst));
    g_return_if_fail(POD_IS_MODULE(src));

    /*
     * Only meaningful between instances of the same type; a mismatch
     * means the caller passed the wrong template.
     */
    g_return_if_fail(G_OBJECT_TYPE(dst) == G_OBJECT_TYPE(src));

    specs = g_object_class_list_properties(G_OBJECT_GET_CLASS(src),
                                           &n_specs);

    for (i = 0; i < n_specs; i++)
    {
        GParamSpec *spec = specs[i];
        GValue      value = G_VALUE_INIT;

        if ((spec->flags & G_PARAM_READABLE) == 0 ||
            (spec->flags & G_PARAM_WRITABLE) == 0)
            continue;

        /* Cannot be assigned after g_object_new(). */
        if ((spec->flags & G_PARAM_CONSTRUCT_ONLY) != 0)
            continue;

        g_value_init(&value, spec->value_type);
        g_object_get_property(G_OBJECT(src), spec->name, &value);
        g_object_set_property(G_OBJECT(dst), spec->name, &value);
        g_value_unset(&value);
    }

    g_free(specs);
}

const gchar *const *
pod_module_get_dependencies(PodModule *self)
{
    g_return_val_if_fail(POD_IS_MODULE(self), NULL);

    return POD_MODULE_GET_CLASS(self)->get_dependencies(self);
}

const gchar *
pod_module_get_config_example(PodModule *self)
{
    g_return_val_if_fail(POD_IS_MODULE(self), NULL);

    return POD_MODULE_GET_CLASS(self)->get_config_example(self);
}

const gchar *
pod_module_get_help(PodModule *self)
{
    g_return_val_if_fail(POD_IS_MODULE(self), NULL);

    return POD_MODULE_GET_CLASS(self)->get_help(self);
}

const PodConstructorParamInfo *
pod_module_get_constructor_params(PodModule *self, guint *n_params)
{
    PodModuleClass *klass;

    g_return_val_if_fail(POD_IS_MODULE(self), NULL);
    g_return_val_if_fail(n_params != NULL, NULL);

    *n_params = 0;
    klass = POD_MODULE_GET_CLASS(self);

    if (klass->get_constructor_params == NULL)
        return NULL;

    return klass->get_constructor_params(self, n_params);
}
