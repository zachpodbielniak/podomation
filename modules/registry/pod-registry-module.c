/*
 * pod-registry-module.c - registry module: helpers + GObject boilerplate
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Polls a Docker Registry v2 repository's tag list and emits on_new_tag.
 *
 * Source logic:  pod-registry-source.c
 * Handler logic: pod-registry-handler.c
 */

#include <podomation.h>
#include <string.h>

#include "pod-registry-private.h"

GVariant *
pod_registry_tag_data(const gchar *repo, const gchar *tag)
{
    GVariantBuilder b;
    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "repo",
                          g_variant_new_string(repo != NULL ? repo : ""));
    g_variant_builder_add(&b, "{sv}", "tag",
                          g_variant_new_string(tag != NULL ? tag : ""));
    return g_variant_ref_sink(g_variant_builder_end(&b));
}

GVariant *
pod_registry_tag_list(PodRegistryModule *self)
{
    GVariantBuilder b;
    GString        *list = g_string_new(NULL);
    guint           n = 0;

    if (self->tags != NULL)
    {
        GHashTableIter it;
        gpointer       key;
        g_hash_table_iter_init(&it, self->tags);
        while (g_hash_table_iter_next(&it, &key, NULL))
        {
            if (n > 0)
                g_string_append_c(list, '\n');
            g_string_append(list, (const gchar *)key);
            n++;
        }
    }

    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&b, "{sv}", "repo",
                          g_variant_new_string(self->repo != NULL
                                                   ? self->repo : ""));
    g_variant_builder_add(&b, "{sv}", "count", g_variant_new_int32((gint)n));
    g_variant_builder_add(&b, "{sv}", "tags", g_variant_new_string(list->str));
    g_string_free(list, TRUE);
    return g_variant_ref_sink(g_variant_builder_end(&b));
}

/* ------------------------------------------------------------------ */
/* GObject type registration                                          */
/* ------------------------------------------------------------------ */

G_DEFINE_FINAL_TYPE_WITH_CODE(PodRegistryModule, pod_registry_module,
    POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE,
                          pod_registry_module_event_source_init)
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          pod_registry_module_event_handler_init))

enum
{
    PROP_0,
    PROP_BASE_URL,
    PROP_REPO,
    PROP_TOKEN,
    PROP_POLL_MIN,
    N_REG_PROPERTIES
};

static GParamSpec *reg_properties[N_REG_PROPERTIES] = { NULL };

static const gchar *
pod_registry_module_get_name(PodModule *module)
{
    (void)module;
    return "registry";
}

static const gchar *
pod_registry_module_get_description(PodModule *module)
{
    (void)module;
    return "Container registry tag monitor (Docker Registry v2)";
}

static const gchar *
pod_registry_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  registry:\n"
        "    enabled: true\n";
}

static const gchar *
pod_registry_module_get_help(PodModule *module)
{
    (void)module;
    return
        "CONFIG\n"
        "  registry:\n"
        "    enabled: true\n"
        "\n"
        "CONSTRUCTOR\n"
        "  new(base_url, repo, [token], [poll_min])\n"
        "    base_url (string, required): e.g. https://registry.example.com\n"
        "    repo (string, required): e.g. myteam/myapp\n"
        "    token (string, optional): bearer token for private registries\n"
        "    poll_min (integer, optional): poll cadence. Default: 5 minutes.\n"
        "\n"
        "BACKEND\n"
        "  Docker Registry v2 /v2/<repo>/tags/list. Polls and diffs the tag set.\n"
        "\n"
        "EVENTS (source)\n"
        "  on_new_tag(TAG)   A new tag appeared in the repository\n"
        "  on_new_tag        ... (unparameterized form)\n"
        "    Data: repo, tag\n"
        "\n"
        "HANDLERS\n"
        "  get_tags    Return the known tag list\n"
        "  refresh     Re-query now\n"
        "\n"
        "EXAMPLES\n"
        "  pod reg = registry->new(\"https://reg.example.com\", \"web/app\");\n"
        "  reg->on_new_tag(\"latest\")\n"
        "      => system->execute(\"kubectl rollout restart deploy/app\");\n"
        "\n"
        "NOTES\n"
        "  - Quote tag names with dots/hyphens: on_new_tag(\"v1.2.3\").\n"
        "  - The first poll seeds the tag set without firing on_new_tag.\n";
}

static gboolean
pod_registry_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_registry_module_deactivate(PodModule *module)
{
    PodRegistryModule *self = POD_REGISTRY_MODULE(module);
    if (self->monitoring)
    {
        PodEventSourceInterface *iface =
            POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(self));
        if (iface->stop != NULL)
            iface->stop(POD_EVENT_SOURCE(self));
    }
}

static void
pod_registry_module_configure(PodModule *module, gpointer config)
{
    (void)module;
    (void)config;
}

static PodModule *
pod_registry_module_create_instance(PodModule   *self,
                                    const gchar *constructor_name,
                                    GPtrArray   *constructor_args)
{
    const gchar *base = "";
    const gchar *repo = "";
    const gchar *token = "";
    guint        poll = REGISTRY_DEFAULT_POLL_MIN;

    (void)self;
    (void)constructor_name;

    if (constructor_args != NULL && constructor_args->len > 0)
        base = g_ptr_array_index(constructor_args, 0);
    if (constructor_args != NULL && constructor_args->len > 1)
        repo = g_ptr_array_index(constructor_args, 1);
    if (constructor_args != NULL && constructor_args->len > 2)
        token = g_ptr_array_index(constructor_args, 2);
    if (constructor_args != NULL && constructor_args->len > 3)
    {
        guint64 v = g_ascii_strtoull(g_ptr_array_index(constructor_args, 3),
                                     NULL, 10);
        if (v > 0 && v <= G_MAXUINT)
            poll = (guint)v;
    }

    return POD_MODULE(g_object_new(POD_TYPE_REGISTRY_MODULE,
                                   "base-url", base, "repo", repo,
                                   "token", token, "poll-min", poll, NULL));
}

static const PodConstructorParamInfo reg_constructor_params[] = {
    { "base_url", "string", "Registry base URL", TRUE },
    { "repo", "string", "Repository path", TRUE },
    { "token", "string", "Bearer token (private registries)", FALSE },
    { "poll_min", "integer", "Poll cadence in minutes. Default: 5.", FALSE }
};

static const PodConstructorParamInfo *
pod_registry_module_get_constructor_params(PodModule *self, guint *n_params)
{
    (void)self;
    *n_params = G_N_ELEMENTS(reg_constructor_params);
    return reg_constructor_params;
}

static void
pod_registry_module_get_property(GObject *object, guint prop_id,
                                 GValue *value, GParamSpec *pspec)
{
    PodRegistryModule *self = POD_REGISTRY_MODULE(object);
    switch (prop_id)
    {
    case PROP_BASE_URL: g_value_set_string(value, self->base_url); break;
    case PROP_REPO:     g_value_set_string(value, self->repo); break;
    case PROP_TOKEN:    g_value_set_string(value, self->token); break;
    case PROP_POLL_MIN: g_value_set_uint(value, self->poll_min); break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_registry_module_set_property(GObject *object, guint prop_id,
                                 const GValue *value, GParamSpec *pspec)
{
    PodRegistryModule *self = POD_REGISTRY_MODULE(object);
    switch (prop_id)
    {
    case PROP_BASE_URL:
        g_free(self->base_url); self->base_url = g_value_dup_string(value);
        break;
    case PROP_REPO:
        g_free(self->repo); self->repo = g_value_dup_string(value);
        break;
    case PROP_TOKEN:
        g_free(self->token); self->token = g_value_dup_string(value);
        break;
    case PROP_POLL_MIN:
        self->poll_min = g_value_get_uint(value);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_registry_module_dispose(GObject *object)
{
    PodRegistryModule *self = POD_REGISTRY_MODULE(object);
    if (self->monitoring)
    {
        PodEventSourceInterface *iface =
            POD_EVENT_SOURCE_GET_IFACE(POD_EVENT_SOURCE(self));
        if (iface->stop != NULL)
            iface->stop(POD_EVENT_SOURCE(self));
    }
    g_clear_object(&self->session);
    g_clear_pointer(&self->base_url, g_free);
    g_clear_pointer(&self->repo, g_free);
    g_clear_pointer(&self->token, g_free);
    g_clear_pointer(&self->tags, g_hash_table_unref);
    G_OBJECT_CLASS(pod_registry_module_parent_class)->dispose(object);
}

static void
pod_registry_module_class_init(PodRegistryModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->get_property = pod_registry_module_get_property;
    object_class->set_property = pod_registry_module_set_property;
    object_class->dispose      = pod_registry_module_dispose;

    module_class->get_name           = pod_registry_module_get_name;
    module_class->get_description    = pod_registry_module_get_description;
    module_class->get_config_example = pod_registry_module_get_config_example;
    module_class->get_help           = pod_registry_module_get_help;
    module_class->activate           = pod_registry_module_activate;
    module_class->deactivate         = pod_registry_module_deactivate;
    module_class->configure          = pod_registry_module_configure;
    module_class->create_instance    = pod_registry_module_create_instance;
    module_class->get_constructor_params =
        pod_registry_module_get_constructor_params;

    reg_properties[PROP_BASE_URL] =
        g_param_spec_string("base-url", "Base URL", "Registry base URL", "",
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY |
                            G_PARAM_STATIC_STRINGS);
    reg_properties[PROP_REPO] =
        g_param_spec_string("repo", "Repo", "Repository path", "",
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY |
                            G_PARAM_STATIC_STRINGS);
    reg_properties[PROP_TOKEN] =
        g_param_spec_string("token", "Token", "Bearer token", "",
                            G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY |
                            G_PARAM_STATIC_STRINGS);
    reg_properties[PROP_POLL_MIN] =
        g_param_spec_uint("poll-min", "Poll minutes", "Poll cadence (minutes)",
                          1, G_MAXUINT, REGISTRY_DEFAULT_POLL_MIN,
                          G_PARAM_READWRITE | G_PARAM_CONSTRUCT_ONLY |
                          G_PARAM_STATIC_STRINGS);

    g_object_class_install_properties(object_class, N_REG_PROPERTIES,
                                      reg_properties);
}

static void
pod_registry_module_init(PodRegistryModule *self)
{
    self->base_url    = g_strdup("");
    self->repo        = g_strdup("");
    self->token       = g_strdup("");
    self->poll_min    = REGISTRY_DEFAULT_POLL_MIN;
    self->monitoring  = FALSE;
    self->context     = NULL;
    self->session     = NULL;
    self->poll_source = NULL;
    self->have_state  = FALSE;
    self->tags = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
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
    return POD_TYPE_REGISTRY_MODULE;
}
