/*
 * pod-bash-context.c - Runtime context for bash handler scripts
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * Implements the PodBashContext functions declared in
 * pod-bash-context.h.  The bash module creates a context, populates
 * it with event data / scope / params, exports environment variables,
 * spawns the bash subprocess, and parses key=value output back into
 * the context results.
 */

#include "bash/pod-bash-context.h"
#include "core/pod-util.h"

#include <string.h>

/* Maximum length for a single environment variable value to prevent
 * memory exhaustion DoS. Linux typically limits env to ~128KB per process,
 * but we set a per-variable limit to be conservative. */
#define MAX_ENV_VAR_LENGTH (16 * 1024)

/* ------------------------------------------------------------------ */
/*  Construction / destruction (internal)                              */
/* ------------------------------------------------------------------ */

PodBashContext *
pod_bash_context_new(void)
{
	PodBashContext *ctx;

	ctx = g_new0(PodBashContext, 1);
	ctx->results = g_hash_table_new_full(g_str_hash, g_str_equal,
	                                     g_free, g_free);
	return ctx;
}

void
pod_bash_context_free(PodBashContext *ctx)
{
	if (ctx == NULL)
		return;

	g_clear_pointer(&ctx->results, g_hash_table_unref);
	g_free(ctx);
}

/* ------------------------------------------------------------------ */
/*  Internal setters                                                   */
/* ------------------------------------------------------------------ */

void
pod_bash_context_set_event_data(PodBashContext *ctx,
                                GVariant       *event_data)
{
	g_return_if_fail(ctx != NULL);
	ctx->event_data = event_data;
}

void
pod_bash_context_set_scope(PodBashContext *ctx,
                           GHashTable     *scope)
{
	g_return_if_fail(ctx != NULL);
	ctx->scope = scope;
}

void
pod_bash_context_set_params(PodBashContext *ctx,
                            GVariant       *params)
{
	g_return_if_fail(ctx != NULL);
	ctx->params = params;
}

void
pod_bash_context_set_engine(PodBashContext *ctx,
                            gpointer        engine)
{
	g_return_if_fail(ctx != NULL);
	ctx->engine = engine;
}

void
pod_bash_context_set_module(PodBashContext *ctx,
                            gpointer        module)
{
	g_return_if_fail(ctx != NULL);
	ctx->module = module;
}

void
pod_bash_context_set_source_config(PodBashContext *ctx,
                                   GHashTable     *config)
{
	g_return_if_fail(ctx != NULL);
	ctx->source_config = config;
}

void
pod_bash_context_set_dispatch_context(PodBashContext *ctx,
                                      GMainContext   *context)
{
	g_return_if_fail(ctx != NULL);
	ctx->dispatch_context = context;
}

/* ------------------------------------------------------------------ */
/*  Getters                                                            */
/* ------------------------------------------------------------------ */

GVariant *
pod_bash_context_get_event_data(PodBashContext *ctx)
{
	g_return_val_if_fail(ctx != NULL, NULL);
	return ctx->event_data;
}

GHashTable *
pod_bash_context_get_scope(PodBashContext *ctx)
{
	g_return_val_if_fail(ctx != NULL, NULL);
	return ctx->scope;
}

GVariant *
pod_bash_context_get_params(PodBashContext *ctx)
{
	g_return_val_if_fail(ctx != NULL, NULL);
	return ctx->params;
}

gpointer
pod_bash_context_get_engine(PodBashContext *ctx)
{
	g_return_val_if_fail(ctx != NULL, NULL);
	return ctx->engine;
}

gpointer
pod_bash_context_get_module(PodBashContext *ctx)
{
	g_return_val_if_fail(ctx != NULL, NULL);
	return ctx->module;
}

GHashTable *
pod_bash_context_get_source_config(PodBashContext *ctx)
{
	g_return_val_if_fail(ctx != NULL, NULL);
	return ctx->source_config;
}

/* ------------------------------------------------------------------ */
/*  Results                                                            */
/* ------------------------------------------------------------------ */

void
pod_bash_context_set_result(PodBashContext *ctx,
                            const gchar    *key,
                            const gchar    *value)
{
	g_return_if_fail(ctx != NULL);
	g_return_if_fail(key != NULL);

	if (ctx->results == NULL)
		ctx->results = g_hash_table_new_full(g_str_hash, g_str_equal,
		                                     g_free, g_free);

	g_hash_table_replace(ctx->results,
	                     g_strdup(key),
	                     g_strdup(value != NULL ? value : ""));
}

const gchar *
pod_bash_context_get_result(PodBashContext *ctx,
                            const gchar    *key)
{
	g_return_val_if_fail(ctx != NULL, NULL);
	g_return_val_if_fail(key != NULL, NULL);

	if (ctx->results == NULL)
		return NULL;

	return (const gchar *)g_hash_table_lookup(ctx->results, key);
}

GVariant *
pod_bash_build_result(PodBashContext *ctx)
{
	GVariantBuilder  builder;
	GHashTableIter   iter;
	gpointer         key;
	gpointer         value;

	g_return_val_if_fail(ctx != NULL, NULL);

	if (ctx->results == NULL || g_hash_table_size(ctx->results) == 0)
		return NULL;

	g_variant_builder_init(&builder, G_VARIANT_TYPE("a{sv}"));

	g_hash_table_iter_init(&iter, ctx->results);
	while (g_hash_table_iter_next(&iter, &key, &value))
	{
		g_variant_builder_add(&builder, "{@sv}",
		                      pod_variant_new_string_lossy((const gchar *)key),
		                      pod_variant_new_string_lossy((const gchar *)value));
	}

	return g_variant_ref_sink(g_variant_builder_end(&builder));
}

/* ------------------------------------------------------------------ */
/*  Environment variable helpers                                       */
/* ------------------------------------------------------------------ */

/**
 * variant_to_env_string:
 * @v: a #GVariant value
 *
 * Converts a GVariant to a string suitable for an environment
 * variable value.  Strings are returned directly; other types
 * use g_variant_print(). Values longer than MAX_ENV_VAR_LENGTH
 * are truncated to prevent memory exhaustion DoS.
 *
 * Returns: (transfer full): a newly-allocated string
 */
static gchar *
variant_to_env_string(GVariant *v)
{
	gchar *result;

	if (v == NULL)
		return g_strdup("");

	if (g_variant_is_of_type(v, G_VARIANT_TYPE_STRING))
		result = g_strdup(g_variant_get_string(v, NULL));
	else
		result = g_variant_print(v, FALSE);

	/* Truncate if too long to prevent DoS */
	if (result != NULL && strlen(result) > MAX_ENV_VAR_LENGTH)
	{
		result[MAX_ENV_VAR_LENGTH] = '\0';
		g_warning("environment variable value truncated from %zu to %d bytes",
		          strlen(result) + 1, MAX_ENV_VAR_LENGTH);
	}

	return result;
}

/**
 * sanitize_env_key:
 * @raw: the raw key string
 *
 * Converts a key to a valid environment variable name fragment
 * by upper-casing and replacing non-alphanumeric characters with
 * underscores.
 *
 * Returns: (transfer full): a newly-allocated sanitized string
 */
static gchar *
sanitize_env_key(const gchar *raw)
{
	gchar *out;
	gsize  i;

	out = g_ascii_strup(raw, -1);
	for (i = 0; out[i] != '\0'; i++)
	{
		if (!g_ascii_isalnum(out[i]))
			out[i] = '_';
	}
	return out;
}

static void
export_variant_dict(GPtrArray   *env_array,
                    const gchar *prefix,
                    GVariant    *dict)
{
	GVariantIter  iter;
	gchar        *key;
	GVariant     *val;

	if (dict == NULL)
		return;

	if (!g_variant_is_of_type(dict, G_VARIANT_TYPE("a{sv}")))
		return;

	g_variant_iter_init(&iter, dict);
	while (g_variant_iter_loop(&iter, "{sv}", &key, &val))
	{
		g_autofree gchar *skey = sanitize_env_key(key);
		g_autofree gchar *sval = variant_to_env_string(val);

		g_ptr_array_add(env_array,
		                g_strdup_printf("%s%s=%s", prefix, skey, sval));
	}
}

static void
export_variant_tuple(GPtrArray   *env_array,
                     const gchar *prefix,
                     GVariant    *tuple)
{
	gsize i;
	gsize n;

	if (tuple == NULL)
		return;

	if (!g_variant_is_of_type(tuple, G_VARIANT_TYPE_TUPLE))
		return;

	n = g_variant_n_children(tuple);
	for (i = 0; i < n; i++)
	{
		g_autoptr(GVariant) child = g_variant_get_child_value(tuple, i);
		g_autofree gchar   *sval  = variant_to_env_string(child);

		g_ptr_array_add(env_array,
		                g_strdup_printf("%s%u=%s", prefix, (guint)i, sval));
	}
}

gchar **
pod_bash_context_export_env(PodBashContext *ctx)
{
	GPtrArray *env_array;
	gchar    **environ_copy;
	gsize      i;

	g_return_val_if_fail(ctx != NULL, NULL);

	env_array = g_ptr_array_new();

	/* Copy current process environment */
	environ_copy = g_get_environ();
	if (environ_copy != NULL)
	{
		for (i = 0; environ_copy[i] != NULL; i++)
			g_ptr_array_add(env_array, g_strdup(environ_copy[i]));
		g_strfreev(environ_copy);
	}

	/* POD_EVENT_DATA_<KEY>=<value> from event_data (a{sv} dict) */
	export_variant_dict(env_array, "POD_EVENT_DATA_", ctx->event_data);

	/* POD_PARAM_<KEY>=<value> from params */
	if (ctx->params != NULL)
	{
		if (g_variant_is_of_type(ctx->params, G_VARIANT_TYPE("a{sv}")))
			export_variant_dict(env_array, "POD_PARAM_", ctx->params);
		else if (g_variant_is_of_type(ctx->params, G_VARIANT_TYPE_TUPLE))
			export_variant_tuple(env_array, "POD_PARAM_", ctx->params);
	}

	/* POD_SCOPE_<RESULT>_<FIELD>=<value> from scope */
	if (ctx->scope != NULL)
	{
		GHashTableIter  scope_iter;
		gpointer        result_name;
		gpointer        result_variant;

		g_hash_table_iter_init(&scope_iter, ctx->scope);
		while (g_hash_table_iter_next(&scope_iter,
		                              &result_name, &result_variant))
		{
			GVariant *rv = (GVariant *)result_variant;

			if (rv == NULL)
				continue;

			if (g_variant_is_of_type(rv, G_VARIANT_TYPE("a{sv}")))
			{
				g_autofree gchar *sname = NULL;
				g_autofree gchar *prefix = NULL;
				GVariantIter      field_iter;
				gchar            *fkey;
				GVariant         *fval;

				sname = sanitize_env_key((const gchar *)result_name);
				prefix = g_strdup_printf("POD_SCOPE_%s_", sname);

				g_variant_iter_init(&field_iter, rv);
				while (g_variant_iter_loop(&field_iter, "{sv}", &fkey, &fval))
				{
					g_autofree gchar *sfkey = sanitize_env_key(fkey);
					g_autofree gchar *sfval = variant_to_env_string(fval);

					g_ptr_array_add(env_array,
					                g_strdup_printf("%s%s=%s",
					                                prefix, sfkey, sfval));
				}
			}
		}
	}

	/* NULL-terminate */
	g_ptr_array_add(env_array, NULL);

	return (gchar **)g_ptr_array_free(env_array, FALSE);
}

/* ------------------------------------------------------------------ */
/*  Output parsing                                                     */
/* ------------------------------------------------------------------ */

void
pod_bash_context_parse_output(PodBashContext *ctx,
                              const gchar    *stdout_text)
{
	gchar **lines;
	gsize   i;

	g_return_if_fail(ctx != NULL);

	if (stdout_text == NULL || *stdout_text == '\0')
		return;

	lines = g_strsplit(stdout_text, "\n", -1);

	for (i = 0; lines[i] != NULL; i++)
	{
		gchar *line = lines[i];
		gchar *eq;
		gchar *key;
		gchar *value;

		/* Skip empty lines */
		if (*line == '\0')
			continue;

		eq = strchr(line, '=');
		if (eq == NULL)
			continue;

		/* Split at first '=' */
		*eq = '\0';
		key   = g_strstrip(line);
		value = g_strstrip(eq + 1);

		/* Skip if key is empty after stripping */
		if (*key == '\0')
			continue;

		pod_bash_context_set_result(ctx, key, value);
	}

	g_strfreev(lines);
}
