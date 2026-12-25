/*
 * pod-module.c - Abstract base class for podomation modules
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */


#include <errno.h>
#include <math.h>

#include "pod-module.h"
#include "../pod-error.h"
#include "../config/pod-config.h"
#include "../core/pod-util.h"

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

    /* What configure() was last given, for the instances made from this
     * module: some settings live in no property. */
    PodConfig  *config;

    /* The inbound credentials configured with a value that came to
     * nothing: a set of property names. */
    GHashTable *unusable;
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

    /*
     * A bare g_object_new() here threw away everything config() had set
     * on the template, a webhook's signing secret and its bind address
     * among them.
     */
    return pod_module_new_instance(self);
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

    g_clear_object(&priv->config);
    g_clear_pointer(&priv->unusable, g_hash_table_unref);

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
    priv->config     = NULL;
    priv->unusable   = g_hash_table_new_full(g_str_hash, g_str_equal,
                                             g_free, NULL);
}

/* --- Settings by name --- */

/* A setting's name as GObject spells it. */
static gchar *
setting_property_name(const gchar *name)
{
    return g_strdelimit(g_strdup(name), "_", '-');
}

/*
 * setting_to_int64:
 *
 * Reads a whole number out of @value, written as a number or as a string
 * of one. A fraction and trailing text are refused rather than dropped.
 */
static gboolean
setting_to_int64(GVariant *value,
                 gint64   *out)
{
    if (g_variant_is_of_type(value, G_VARIANT_TYPE_INT64))
    {
        *out = g_variant_get_int64(value);
        return TRUE;
    }

    if (g_variant_is_of_type(value, G_VARIANT_TYPE_DOUBLE))
    {
        gdouble number = g_variant_get_double(value);

        if (number != floor(number) || fabs(number) > 9007199254740992.0)
            return FALSE;
        *out = (gint64)number;
        return TRUE;
    }

    if (g_variant_is_of_type(value, G_VARIANT_TYPE_STRING))
        return g_ascii_string_to_signed(g_variant_get_string(value, NULL),
                                        10, G_MININT64, G_MAXINT64, out,
                                        NULL);

    return FALSE;
}

static gboolean
setting_to_double(GVariant *value,
                  gdouble  *out)
{
    if (g_variant_is_of_type(value, G_VARIANT_TYPE_DOUBLE))
    {
        *out = g_variant_get_double(value);
        return TRUE;
    }

    if (g_variant_is_of_type(value, G_VARIANT_TYPE_INT64))
    {
        *out = (gdouble)g_variant_get_int64(value);
        return TRUE;
    }

    if (g_variant_is_of_type(value, G_VARIANT_TYPE_STRING))
    {
        const gchar *text = g_variant_get_string(value, NULL);
        gchar       *end = NULL;

        *out = g_ascii_strtod(text, &end);
        return end != text && *end == '\0' && isfinite(*out);
    }

    return FALSE;
}

static gboolean
setting_to_boolean(GVariant *value,
                   gboolean *out)
{
    static const gchar *const yes[] = { "true", "yes", "on", "1", NULL };
    static const gchar *const no[]  = { "false", "no", "off", "0", NULL };
    gint64 number;

    if (g_variant_is_of_type(value, G_VARIANT_TYPE_BOOLEAN))
    {
        *out = g_variant_get_boolean(value);
        return TRUE;
    }

    if (g_variant_is_of_type(value, G_VARIANT_TYPE_STRING))
    {
        g_autofree gchar *lower = NULL;

        lower = g_ascii_strdown(g_variant_get_string(value, NULL), -1);
        *out = g_strv_contains(yes, lower);
        return *out || g_strv_contains(no, lower);
    }

    if (setting_to_int64(value, &number) && (number == 0 || number == 1))
    {
        *out = (number == 1);
        return TRUE;
    }

    return FALSE;
}

static gchar *
setting_to_string(GVariant *value)
{
    if (g_variant_is_of_type(value, G_VARIANT_TYPE_STRING))
        return g_variant_dup_string(value, NULL);

    if (g_variant_is_of_type(value, G_VARIANT_TYPE_DOUBLE))
        return pod_double_to_string(g_variant_get_double(value));

    return g_variant_print(value, FALSE);
}

/*
 * setting_to_value:
 *
 * Converts @value into @out, which is initialised to the property's type.
 * Handing a string to an integer property through g_object_set()'s
 * varargs, as this used to, set the port to part of a pointer; handing an
 * integer to a string one read an address made of it.
 */
static gboolean
setting_to_value(GParamSpec *pspec,
                 GVariant   *value,
                 GValue     *out)
{
    gint64   integer = 0;
    gdouble  number = 0.0;
    gboolean flag = FALSE;

    switch (G_TYPE_FUNDAMENTAL(pspec->value_type))
    {
    case G_TYPE_STRING:
        g_value_take_string(out, setting_to_string(value));
        return TRUE;

    case G_TYPE_BOOLEAN:
        if (!setting_to_boolean(value, &flag))
            return FALSE;
        g_value_set_boolean(out, flag);
        return TRUE;

    case G_TYPE_INT:
        if (!setting_to_int64(value, &integer) ||
            integer < G_MININT || integer > G_MAXINT)
            return FALSE;
        g_value_set_int(out, (gint)integer);
        return TRUE;

    case G_TYPE_UINT:
        if (!setting_to_int64(value, &integer) ||
            integer < 0 || integer > (gint64)G_MAXUINT)
            return FALSE;
        g_value_set_uint(out, (guint)integer);
        return TRUE;

    case G_TYPE_INT64:
        if (!setting_to_int64(value, &integer))
            return FALSE;
        g_value_set_int64(out, integer);
        return TRUE;

    case G_TYPE_UINT64:
        if (!setting_to_int64(value, &integer) || integer < 0)
            return FALSE;
        g_value_set_uint64(out, (guint64)integer);
        return TRUE;

    case G_TYPE_DOUBLE:
        if (!setting_to_double(value, &number))
            return FALSE;
        g_value_set_double(out, number);
        return TRUE;

    default:
        return FALSE;
    }
}

/*
 * module_store_setting:
 *
 * Sets one property from a value that is ready to be used, or says why
 * it cannot be. An error names the setting and never its value, which
 * may be a password.
 */
static gboolean
module_store_setting(PodModule    *self,
                     const gchar  *property_name,
                     GVariant     *value,
                     GError      **error)
{
    PodModulePrivate *priv = pod_module_get_instance_private(self);
    const gchar      *module_name = pod_module_get_name(self);
    GParamSpec       *pspec;
    GValue            converted = G_VALUE_INIT;

    pspec = g_object_class_find_property(G_OBJECT_GET_CLASS(self),
                                         property_name);

    if (pspec == NULL)
    {
        g_set_error(error, POD_ERROR, POD_ERROR_DSL_INVALID_BINDING,
                    "Module '%s' has no property '%s'",
                    module_name, property_name);
        return FALSE;
    }

    if ((pspec->flags & G_PARAM_WRITABLE) == 0 ||
        (pspec->flags & G_PARAM_CONSTRUCT_ONLY) != 0)
    {
        g_set_error(error, POD_ERROR, POD_ERROR_DSL_INVALID_BINDING,
                    "Module '%s' cannot be given '%s' this way",
                    module_name, property_name);
        return FALSE;
    }

    g_value_init(&converted, pspec->value_type);

    /* Validating changes a value that is out of range, and says so. */
    if (!setting_to_value(pspec, value, &converted) ||
        g_param_value_validate(pspec, &converted))
    {
        g_value_unset(&converted);
        g_set_error(error, POD_ERROR, POD_ERROR_DSL_INVALID_BINDING,
                    "Module '%s': the value given for '%s' is not one it "
                    "can have (it is a %s)", module_name, property_name,
                    g_type_name(pspec->value_type));
        return FALSE;
    }

    g_object_set_property(G_OBJECT(self), property_name, &converted);
    g_value_unset(&converted);

    /* Whatever was wrong with an earlier value went with it. */
    g_hash_table_remove(priv->unusable, property_name);
    return TRUE;
}

gboolean
pod_module_set_setting(PodModule    *self,
                       const gchar  *name,
                       GVariant     *value,
                       GError      **error)
{
    PodModulePrivate    *priv;
    g_autofree gchar    *property_name = NULL;
    g_autoptr(GVariant)  used = NULL;
    gboolean             unresolved = FALSE;

    g_return_val_if_fail(POD_IS_MODULE(self), FALSE);
    g_return_val_if_fail(name != NULL, FALSE);
    g_return_val_if_fail(value != NULL, FALSE);

    priv = pod_module_get_instance_private(self);
    property_name = setting_property_name(name);

    if (g_variant_is_of_type(value, G_VARIANT_TYPE_STRING))
        used = g_variant_ref_sink(g_variant_new_take_string(
            pod_config_expand_setting(name,
                                      g_variant_get_string(value, NULL),
                                      &unresolved)));
    else
        used = g_variant_ref(value);

    if (!module_store_setting(self, property_name, used, error))
        return FALSE;

    if (unresolved && pod_config_setting_is_inbound_credential(name))
        g_hash_table_add(priv->unusable, g_strdup(property_name));

    return TRUE;
}

const gchar *
pod_module_constructor_arg(GPtrArray *constructor_args,
                           guint      index)
{
    const gchar *arg;

    if (constructor_args == NULL || index >= constructor_args->len)
        return NULL;

    arg = g_ptr_array_index(constructor_args, index);
    return (arg != NULL && arg[0] != '\0') ? arg : NULL;
}

gboolean
pod_module_apply_constructor_arg(PodModule   *self,
                                 const gchar *property_name,
                                 GPtrArray   *constructor_args,
                                 guint        index)
{
    g_autoptr(GVariant) value = NULL;
    g_autoptr(GError)   error = NULL;
    const gchar        *arg;
    gchar              *end = NULL;
    gint64              number;

    g_return_val_if_fail(POD_IS_MODULE(self), FALSE);
    g_return_val_if_fail(property_name != NULL, FALSE);

    arg = pod_module_constructor_arg(constructor_args, index);
    if (arg == NULL)
        return FALSE;

    /* The engine has expanded the arguments already. */
    value = g_variant_ref_sink(pod_variant_new_string_lossy(arg));
    if (module_store_setting(self, property_name, value, &error))
        return TRUE;

    /*
     * "30s" was read as 30 when each module parsed its own arguments, so
     * it still is, but not without a word.
     */
    number = g_ascii_strtoll(arg, &end, 10);
    if (end != arg && *end != '\0')
    {
        g_autoptr(GVariant) leading = NULL;

        leading = g_variant_ref_sink(g_variant_new_int64(number));
        if (module_store_setting(self, property_name, leading, NULL))
        {
            g_warning("%s; it was read as %" G_GINT64_FORMAT,
                      error->message, number);
            return TRUE;
        }
    }

    g_warning("%s; its configured value is kept", error->message);
    return FALSE;
}

/* The `modules:` block a module reads: its name, with one exception. */
static const gchar *
module_config_name(PodModule *self)
{
    const gchar *name = pod_module_get_name(self);

    return g_strcmp0(name, "engine") == 0 ? "engine_event" : name;
}

/* Keys the config file has by another name than the property's. */
static const struct
{
    const gchar *block;
    const gchar *key;
    const gchar *property;
} setting_aliases[] = {
    { "forgejo_poll", "poll_interval_seconds", "poll-interval" },
    { "socket",       "default_address",       "address" },
    { "socket",       "default_port",          "port" },
    { "udev",         "devtype_filter",        "devtype" },
    { "udev",         "subsystem_filter",      "subsystem" }
};

/* Applies each of @settings, a block's keys and values. */
static void
module_apply_settings(PodModule   *self,
                      const gchar *block,
                      GHashTable  *settings,
                      gboolean     report)
{
    GHashTableIter iter;
    gpointer       key;
    gpointer       text;

    if (settings == NULL)
        return;

    g_hash_table_iter_init(&iter, settings);
    while (g_hash_table_iter_next(&iter, &key, &text))
    {
        g_autofree gchar    *property_name = setting_property_name(key);
        g_autoptr(GVariant)  value = NULL;
        g_autoptr(GError)    error = NULL;
        guint                i;

        for (i = 0; i < G_N_ELEMENTS(setting_aliases); i++)
        {
            if (g_str_equal(setting_aliases[i].block, block) &&
                g_str_equal(setting_aliases[i].key, key))
            {
                g_free(property_name);
                property_name = g_strdup(setting_aliases[i].property);
            }
        }

        value = g_variant_ref_sink(pod_variant_new_string_lossy(text));
        if (!module_store_setting(self, property_name, value, &error) &&
            report)
            g_warning("pod-module: modules.%s.%s is ignored: %s",
                      block, (const gchar *)key, error->message);
    }
}

/*
 * module_take_config_settings:
 *
 * Applies what configure() does not: the keys of the module's block that
 * PodModuleConfigs has no field for; those it has one for, when the module
 * has no configure() to look at them; and which credentials named an
 * environment variable that is not there.
 */
static void
module_take_config_settings(PodModule *self,
                            PodConfig *config,
                            gboolean   report)
{
    PodModulePrivate *priv = pod_module_get_instance_private(self);
    const gchar      *block = module_config_name(self);
    GHashTable       *unresolved;
    GHashTableIter    iter;
    gpointer          key;

    if (block == NULL)
        return;

    module_apply_settings(self, block,
                          pod_config_get_module_settings(config, block),
                          report);
    if (POD_MODULE_GET_CLASS(self)->configure == pod_module_real_configure)
        module_apply_settings(self, block,
                              pod_config_get_module_fields(config, block),
                              report);

    unresolved = pod_config_get_unresolved_settings(config, block);
    if (unresolved != NULL)
    {
        g_hash_table_iter_init(&iter, unresolved);
        while (g_hash_table_iter_next(&iter, &key, NULL))
        {
            if (pod_config_setting_is_inbound_credential(key))
                g_hash_table_add(priv->unusable, setting_property_name(key));
        }
    }
}

/* Configures @self; @report when a setting it has no use for is news. */
static void
module_configure(PodModule *self,
                 gpointer   config,
                 gboolean   report)
{
    PodModulePrivate *priv = pod_module_get_instance_private(self);

    POD_MODULE_GET_CLASS(self)->configure(self, config);
    priv->configured = TRUE;

    if (config == NULL)
        return;

    g_set_object(&priv->config, POD_CONFIG(config));
    module_take_config_settings(self, POD_CONFIG(config), report);
}

gboolean
pod_module_check_credentials(PodModule  *self,
                             GError    **error)
{
    PodModulePrivate *priv;
    GHashTableIter    iter;
    gpointer          key;

    g_return_val_if_fail(POD_IS_MODULE(self), FALSE);

    priv = pod_module_get_instance_private(self);

    g_hash_table_iter_init(&iter, priv->unusable);
    while (g_hash_table_iter_next(&iter, &key, NULL))
    {
        GParamSpec       *pspec;
        g_autofree gchar *setting = NULL;

        /* One that has a value after all was given it some other way. */
        pspec = g_object_class_find_property(G_OBJECT_GET_CLASS(self), key);
        if (pspec != NULL && pspec->value_type == G_TYPE_STRING)
        {
            g_autofree gchar *current = NULL;

            g_object_get(self, (const gchar *)key, &current, NULL);
            if (current != NULL && current[0] != '\0')
                continue;
        }

        setting = g_strdelimit(g_strdup(key), "-", '_');
        g_set_error(error, POD_ERROR, POD_ERROR_CONFIG_INVALID,
                    "%s: %s names an environment variable that is not set; "
                    "not listening, because every caller would be accepted",
                    pod_module_get_name(self), setting);
        return FALSE;
    }

    return TRUE;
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
    g_return_if_fail(POD_IS_MODULE(self));

    module_configure(self, config, TRUE);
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
    PodModule *instance;

    g_return_val_if_fail(POD_IS_MODULE(self), NULL);

    instance = POD_MODULE_GET_CLASS(self)->create_instance(
        self, constructor_name, constructor_args);

    /* The one setting every module has, for the modules that copy their
     * own and knew nothing of it. */
    if (instance != NULL)
        pod_module_set_priority(instance, pod_module_get_priority(self));

    return instance;
}

PodModule *
pod_module_new_instance(PodModule *tmpl)
{
    PodModule *instance;

    g_return_val_if_fail(POD_IS_MODULE(tmpl), NULL);

    instance = g_object_new(G_OBJECT_TYPE(tmpl), NULL);
    pod_module_inherit_config(instance, tmpl);

    return instance;
}

void
pod_module_inherit_config(PodModule *dst,
                          PodModule *src)
{
    PodModulePrivate *src_priv;
    PodModulePrivate *dst_priv;
    GHashTableIter    iter;
    gpointer          key;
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

    src_priv = pod_module_get_instance_private(src);
    dst_priv = pod_module_get_instance_private(dst);

    /*
     * The settings that are fields and not properties first: http's basic
     * authentication, a homeserver's token, a poll interval. The template
     * has said what was wrong with them already.
     */
    if (src_priv->config != NULL)
        module_configure(dst, src_priv->config, FALSE);

    specs = g_object_class_list_properties(G_OBJECT_GET_CLASS(src),
                                           &n_specs);

    for (i = 0; i < n_specs; i++)
    {
        GParamSpec *spec = specs[i];
        GValue      value = G_VALUE_INIT;
        GValue      current = G_VALUE_INIT;

        if ((spec->flags & G_PARAM_READABLE) == 0 ||
            (spec->flags & G_PARAM_WRITABLE) == 0)
            continue;

        /* Cannot be assigned after g_object_new(). */
        if ((spec->flags & G_PARAM_CONSTRUCT_ONLY) != 0)
            continue;

        g_value_init(&value, spec->value_type);
        g_value_init(&current, spec->value_type);
        g_object_get_property(G_OBJECT(src), spec->name, &value);
        g_object_get_property(G_OBJECT(dst), spec->name, &current);

        /* Setting one that is right already would say somebody chose it. */
        if (g_param_values_cmp(spec, &value, &current) != 0)
            g_object_set_property(G_OBJECT(dst), spec->name, &value);

        g_value_unset(&value);
        g_value_unset(&current);
    }

    g_free(specs);

    /* Exactly @src's: one it has been given since is no longer missing. */
    g_hash_table_remove_all(dst_priv->unusable);
    g_hash_table_iter_init(&iter, src_priv->unusable);
    while (g_hash_table_iter_next(&iter, &key, NULL))
        g_hash_table_add(dst_priv->unusable, g_strdup(key));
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
