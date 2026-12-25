/*
 * pod-registry-module.c - Registry v2 module and constructor introspection
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include <podomation.h>
#include <string.h>
#include "pod-registry-private.h"

/* Stable ordering makes snapshots useful in logs as well as scripts. */
GVariant *
pod_registry_tag_list(PodRegistryModule *self)
{
	GVariantBuilder builder;
	g_autoptr(GString) list = g_string_new(NULL);
	GList *keys = g_list_sort(g_hash_table_get_keys(self->tags), (GCompareFunc)g_strcmp0);
	GList *item;
	for (item = keys; item != NULL; item = item->next)
	{
		if (item != keys) g_string_append_c(list, '\n');
		g_string_append(list, (const gchar *)item->data);
	}
	g_list_free(keys);
	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "repo", pod_variant_new_string_lossy(self->repo != NULL ? self->repo : ""));
	g_variant_builder_add(&builder, "{sv}", "count", g_variant_new_int32((gint)g_hash_table_size(self->tags)));
	g_variant_builder_add(&builder, "{sv}", "tags", pod_variant_new_string_lossy(list->str));
	g_variant_builder_add(&builder, "{sv}", "initialized", pod_variant_new_string_lossy(self->have_state ? "true" : "false"));
	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/* Cache reads never perform network I/O and distinguish absence from baseline. */
GVariant *
pod_registry_digest_data(PodRegistryModule *self, const gchar *tag)
{
	GVariantBuilder builder;
	const gchar *digest = g_hash_table_lookup(self->tags, tag);
	g_variant_builder_init(&builder, G_VARIANT_TYPE_VARDICT);
	g_variant_builder_add(&builder, "{sv}", "repo", pod_variant_new_string_lossy(self->repo != NULL ? self->repo : ""));
	g_variant_builder_add(&builder, "{sv}", "tag", pod_variant_new_string_lossy(tag));
	g_variant_builder_add(&builder, "{sv}", "digest", pod_variant_new_string_lossy(digest != NULL ? digest : ""));
	g_variant_builder_add(&builder, "{sv}", "found", pod_variant_new_string_lossy(digest != NULL ? "true" : "false"));
	g_variant_builder_add(&builder, "{sv}", "initialized", pod_variant_new_string_lossy(self->have_state ? "true" : "false"));
	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

G_DEFINE_FINAL_TYPE_WITH_CODE(PodRegistryModule, pod_registry_module, POD_TYPE_MODULE,
	G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_SOURCE, pod_registry_module_event_source_init)
	G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER, pod_registry_module_event_handler_init))

enum {
	PROP_0, PROP_BASE_URL, PROP_REPO, PROP_TOKEN, PROP_POLL_MIN,
	PROP_TAG_PATTERN, PROP_USERNAME, PROP_PASSWORD, N_REG_PROPERTIES
};
static GParamSpec *reg_properties[N_REG_PROPERTIES];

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
	return "Registry v2 tag, manifest digest and availability monitor";
}

static const gchar *
pod_registry_module_get_config_example(PodModule *module)
{
	(void)module;
	return "  registry:\n    enabled: true\n";
}

static const gchar *
pod_registry_module_get_help(PodModule *module)
{
	(void)module;
	return
		"CONFIG\n"
		"  Per-pod constructor configuration; modules.registry YAML options are unused.\n\n"
		"CONSTRUCTOR\n"
		"  new(base_url, repo, [token], [poll_min], [tag_pattern], [username], [password])\n"
		"    base_url: Registry v2 HTTP(S) endpoint, e.g. https://quay.io or https://ghcr.io\n"
		"    Docker Hub: https://registry-1.docker.io, repo library/alpine or owner/image\n"
		"    repo: exact repository path, one pod per repository/registry\n"
		"    token: optional pre-issued registry bearer token (default empty)\n"
		"    poll_min: positive interval in minutes (default 5)\n"
		"    tag_pattern: exact tag or * / ? glob (default *); exact tags skip enumeration\n"
		"    username/password: optional login/PAT/robot credentials for Basic or token exchange\n\n"
		"EVENTS (source)\n"
		"  on_new_tag / on_new_tag(TAG): tag appeared\n"
		"  on_tag_updated / on_tag_updated(TAG): manifest digest changed (including latest repush)\n"
		"  on_tag_removed / on_tag_removed(TAG): tag disappeared\n"
		"    Data: registry, repo, tag, digest, previous_digest\n"
		"  on_poll_failed: first failed poll; on_recovered: first subsequent successful poll\n"
		"    Data: registry, repo, status_code, retry_after, message\n\n"
		"HANDLERS\n"
		"  get_tags(): cached sorted newline-separated tags, count, repo, initialized\n"
		"  get_digest(tag): cached repo, tag, digest, found, initialized\n"
		"  refresh(): queue/coalesce a poll; ok means accepted, not completed\n"
		"    Returns false for invalid config or active retry delay. Invoke on the named pod.\n\n"
		"EXAMPLES\n"
		"  pod reg = registry->new(\"https://registry-1.docker.io\", \"library/alpine\", \"\", 5, \"latest\");\n"
		"  reg->on_tag_updated(\"latest\") => log->write_info(\"new digest {event->digest}\");\n\n"
		"NOTES\n"
		"  First successful poll after start establishes a silent baseline. State is in memory.\n"
		"  Public bearer challenges are negotiated automatically; private credentials need pull access.\n"
		"  Failed/incomplete polls preserve the last snapshot. Requests are cancellable with 30s I/O timeout.\n"
		"  HTTP is explicit opt-in; TLS verification stays enabled. Redirects stay on the same origin.\n"
		"  Bounds: 8 MiB/response, 1000 pages, 10000 selected tags; server Retry-After capped at one day.\n"
		"  Polling can miss intermediate pushes and cannot observe identical-digest pushes, pulls, scans or audit events.\n"
		"  Exact-tag 404 means absent; wildcard repository 404 is a poll failure.\n"
		"  Quote tags with punctuation. Bare and parameterized tag events are both emitted.\n";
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
	/* stop is idempotent and also cancels standalone refreshes. */
	pod_event_source_stop(POD_EVENT_SOURCE(module));
}

static void
pod_registry_module_configure(PodModule *module, gpointer config)
{
	(void)module;
	(void)config;
}

/* Keep the first four arguments compatible with the original tag watcher.
 * Reject malformed numbers instead of silently replacing them with defaults. */
static PodModule *
pod_registry_module_create_instance(PodModule *self, const gchar *constructor_name, GPtrArray *args)
{
	static const gchar *const names[] = {
		"base-url", "repo", "token", "poll-min", "tag-pattern", "username", "password"
	};
	g_autoptr(PodModule) instance = NULL;
	const gchar *arg;
	guint64 poll;
	guint i;
	if (g_strcmp0(constructor_name, "new") != 0 || (args != NULL && args->len > G_N_ELEMENTS(names)))
		return NULL;
	/* Keyword constructors pad omitted optional positions with empty
	 * strings. Those keep what the module was configured with. */
	instance = pod_module_new_instance(self);
	for (i = 0; args != NULL && i < args->len; i++)
	{
		if (g_ptr_array_index(args, i) == NULL) return NULL;
		arg = pod_module_constructor_arg(args, i);
		if (arg == NULL) continue;
		if (i == 3)
		{
			if (!g_ascii_string_to_unsigned(arg, 10, 1, G_MAXUINT / 60, &poll, NULL)) return NULL;
			g_object_set(instance, "poll-min", (guint)poll, NULL);
		}
		else
			g_object_set(instance, names[i], arg, NULL);
	}
	if (!pod_registry_validate(POD_REGISTRY_MODULE(instance), NULL)) return NULL;
	return (PodModule *)g_steal_pointer(&instance);
}

static const PodConstructorParamInfo *
pod_registry_module_get_constructor_params(PodModule *self, guint *n_params)
{
	static const PodConstructorParamInfo params[] = {
		{ "base_url", "string", "Registry v2 HTTP(S) base URL; required unless configured", FALSE },
		{ "repo", "string", "Repository path (Docker Hub official images use library/name); required unless configured", FALSE },
		{ "token", "string", "Optional pre-issued bearer token", FALSE },
		{ "poll_min", "integer", "Poll interval in minutes; default 5", FALSE },
		{ "tag_pattern", "string", "Exact tag or */? glob; default *", FALSE },
		{ "username", "string", "Login/robot name for Basic or bearer exchange", FALSE },
		{ "password", "string", "Login password or personal/robot access token", FALSE }
	};
	(void)self;
	*n_params = G_N_ELEMENTS(params);
	return params;
}

static void
pod_registry_module_get_property(GObject *object, guint prop_id, GValue *value, GParamSpec *pspec)
{
	PodRegistryModule *self = POD_REGISTRY_MODULE(object);
	switch (prop_id) {
	case PROP_BASE_URL: g_value_set_string(value, self->base_url); break;
	case PROP_REPO: g_value_set_string(value, self->repo); break;
	case PROP_TOKEN: g_value_set_string(value, self->token); break;
	case PROP_POLL_MIN: g_value_set_uint(value, self->poll_min); break;
	case PROP_TAG_PATTERN: g_value_set_string(value, self->tag_pattern); break;
	case PROP_USERNAME: g_value_set_string(value, self->username); break;
	case PROP_PASSWORD: g_value_set_string(value, self->password); break;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec); break;
	}
}

static void
pod_registry_module_set_property(GObject *object, guint prop_id, const GValue *value, GParamSpec *pspec)
{
	PodRegistryModule *self = POD_REGISTRY_MODULE(object);
	gchar **target = NULL;
	switch (prop_id) {
	case PROP_BASE_URL: target = &self->base_url; break;
	case PROP_REPO: target = &self->repo; break;
	case PROP_TOKEN: target = &self->token; break;
	case PROP_TAG_PATTERN: target = &self->tag_pattern; break;
	case PROP_USERNAME: target = &self->username; break;
	case PROP_PASSWORD: target = &self->password; break;
	case PROP_POLL_MIN: self->poll_min = g_value_get_uint(value); return;
	default: G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec); return;
	}
	g_free(*target);
	*target = g_value_dup_string(value);
}

static void
pod_registry_module_dispose(GObject *object)
{
	pod_event_source_stop(POD_EVENT_SOURCE(object));
	G_OBJECT_CLASS(pod_registry_module_parent_class)->dispose(object);
}

static void
pod_registry_module_finalize(GObject *object)
{
	PodRegistryModule *self = POD_REGISTRY_MODULE(object);
	g_free(self->base_url);
	g_free(self->repo);
	g_free(self->token);
	g_free(self->tag_pattern);
	g_free(self->username);
	g_free(self->password);
	g_hash_table_unref(self->tags);
	G_OBJECT_CLASS(pod_registry_module_parent_class)->finalize(object);
}

static void
pod_registry_module_class_init(PodRegistryModuleClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS(klass);
	PodModuleClass *module_class = POD_MODULE_CLASS(klass);
	GParamFlags flags = G_PARAM_READWRITE | G_PARAM_CONSTRUCT | G_PARAM_STATIC_STRINGS;
	object_class->get_property = pod_registry_module_get_property;
	object_class->set_property = pod_registry_module_set_property;
	object_class->dispose = pod_registry_module_dispose;
	object_class->finalize = pod_registry_module_finalize;
	module_class->get_name = pod_registry_module_get_name;
	module_class->get_description = pod_registry_module_get_description;
	module_class->get_config_example = pod_registry_module_get_config_example;
	module_class->get_help = pod_registry_module_get_help;
	module_class->activate = pod_registry_module_activate;
	module_class->deactivate = pod_registry_module_deactivate;
	module_class->configure = pod_registry_module_configure;
	module_class->create_instance = pod_registry_module_create_instance;
	module_class->get_constructor_params = pod_registry_module_get_constructor_params;
	reg_properties[PROP_BASE_URL] = g_param_spec_string("base-url", "Base URL", "Registry v2 endpoint", "", flags);
	reg_properties[PROP_REPO] = g_param_spec_string("repo", "Repository", "Repository path", "", flags);
	reg_properties[PROP_TOKEN] = g_param_spec_string("token", "Token", "Pre-issued bearer token", "", flags);
	reg_properties[PROP_POLL_MIN] = g_param_spec_uint("poll-min", "Poll minutes", "Interval in minutes", 1, G_MAXUINT / 60, REGISTRY_DEFAULT_POLL_MIN, flags);
	reg_properties[PROP_TAG_PATTERN] = g_param_spec_string("tag-pattern", "Tag pattern", "Exact tag or */? glob", "*", flags);
	reg_properties[PROP_USERNAME] = g_param_spec_string("username", "Username", "Login/robot account name", "", flags);
	reg_properties[PROP_PASSWORD] = g_param_spec_string("password", "Password", "Login password or PAT", "", flags);
	g_object_class_install_properties(object_class, N_REG_PROPERTIES, reg_properties);
}

static void
pod_registry_module_init(PodRegistryModule *self)
{
	/* GObject initializes scalar runtime state; construct properties own strings. */
	self->tags = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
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
