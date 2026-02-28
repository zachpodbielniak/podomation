/*
 * pod-config-compiler.c - C config compilation via crispy
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 *
 * Compiles a user-supplied config.c into a shared object using
 * crispy's GCC compiler and file cache, then loads it and calls
 * pod_config_init() to apply programmatic overrides.
 */

#include <glib.h>
#include <glib-object.h>
#include <gmodule.h>
#include <crispy.h>

#include "pod-config-compiler.h"
#include "pod-config.h"
#include "../pod-error.h"

/* ------------------------------------------------------------------ */
/* Instance struct                                                     */
/* ------------------------------------------------------------------ */

struct _PodConfigCompiler
{
	GObject              parent_instance;

	CrispyGccCompiler   *gcc;
	CrispyFileCache     *cache;
};

G_DEFINE_FINAL_TYPE(PodConfigCompiler, pod_config_compiler, G_TYPE_OBJECT)

/* ------------------------------------------------------------------ */
/* GObject lifecycle                                                   */
/* ------------------------------------------------------------------ */

static void
pod_config_compiler_dispose(GObject *object)
{
	PodConfigCompiler *self = POD_CONFIG_COMPILER(object);

	g_clear_object(&self->gcc);
	g_clear_object(&self->cache);

	G_OBJECT_CLASS(pod_config_compiler_parent_class)->dispose(object);
}

static void
pod_config_compiler_class_init(PodConfigCompilerClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS(klass);

	object_class->dispose = pod_config_compiler_dispose;
}

static void
pod_config_compiler_init(PodConfigCompiler *self)
{
	self->gcc   = NULL;
	self->cache = NULL;
}

/* ------------------------------------------------------------------ */
/* Construction                                                        */
/* ------------------------------------------------------------------ */

PodConfigCompiler *
pod_config_compiler_new(GError **error)
{
	PodConfigCompiler *self;
	CrispyGccCompiler *gcc;
	CrispyFileCache   *cache;
	g_autofree gchar  *cache_dir = NULL;

	gcc = crispy_gcc_compiler_new(error);
	if (gcc == NULL)
		return NULL;

	/* Use a podomation-specific cache directory */
	cache_dir = g_build_filename(g_get_user_cache_dir(),
	                             "podomation", "config-cache", NULL);
	cache = crispy_file_cache_new_with_dir(cache_dir);

	self = (PodConfigCompiler *)g_object_new(POD_TYPE_CONFIG_COMPILER, NULL);
	self->gcc   = gcc;
	self->cache = cache;

	return self;
}

/* ------------------------------------------------------------------ */
/* Config file search                                                  */
/* ------------------------------------------------------------------ */

gchar *
pod_config_compiler_find_config(PodConfigCompiler *self)
{
	const gchar *xdg_config;
	gchar       *path;

	g_return_val_if_fail(POD_IS_CONFIG_COMPILER(self), NULL);

	/* 1. $XDG_CONFIG_HOME/podomation/config.c */
	xdg_config = g_get_user_config_dir();
	if (xdg_config != NULL) {
		path = g_build_filename(xdg_config, "podomation",
		                        "config.c", NULL);
		if (g_file_test(path, G_FILE_TEST_IS_REGULAR))
			return path;
		g_free(path);
	}

	/* 2. /etc/podomation/config.c */
	path = g_strdup("/etc/podomation/config.c");
	if (g_file_test(path, G_FILE_TEST_IS_REGULAR))
		return path;
	g_free(path);

	/* 3. /usr/share/podomation/config.c */
	path = g_strdup("/usr/share/podomation/config.c");
	if (g_file_test(path, G_FILE_TEST_IS_REGULAR))
		return path;
	g_free(path);

	return NULL;
}

/* ------------------------------------------------------------------ */
/* Compile                                                             */
/* ------------------------------------------------------------------ */

gchar *
pod_config_compiler_compile(PodConfigCompiler  *self,
                            const gchar        *source_path,
                            gboolean            force,
                            GError            **error)
{
	g_autofree gchar *source_content = NULL;
	g_autofree gchar *hash           = NULL;
	g_autofree gchar *so_path        = NULL;
	g_autofree gchar *extra_flags    = NULL;
	const gchar      *compiler_ver;
	gboolean          ok;

	g_return_val_if_fail(POD_IS_CONFIG_COMPILER(self), NULL);
	g_return_val_if_fail(source_path != NULL, NULL);

	/* Read source file */
	ok = g_file_get_contents(source_path, &source_content, NULL, error);
	if (!ok)
		return NULL;

	/*
	 * Build extra compiler flags.  The crispy GCC compiler already
	 * provides base GLib/GObject/GIO/GModule flags via its
	 * get_base_flags() method.  We add the podomation header
	 * include path(s) so #include <podomation.h> works.
	 *
	 * POD_INCLUDEDIR is set by the build system (config.mk) to the
	 * installed header location (e.g. /usr/local/include).
	 * During development builds, -I flags for the src/ tree are
	 * already baked into the compiler's base flags via pkg-config
	 * or direct -I in the Makefile.
	 */
#ifdef POD_INCLUDEDIR
	extra_flags = g_strdup("-I" POD_INCLUDEDIR);
#else
	extra_flags = g_strdup("");
#endif

	/*
	 * Compute content hash for cache lookup.
	 * Key = SHA256(source + extra_flags + compiler_version).
	 */
	compiler_ver = crispy_compiler_get_version(
		CRISPY_COMPILER(self->gcc));
	hash = crispy_cache_provider_compute_hash(
		CRISPY_CACHE_PROVIDER(self->cache),
		source_content, -1,
		extra_flags, compiler_ver);

	/* Check cache (unless forced) */
	if (!force &&
	    crispy_cache_provider_has_valid(CRISPY_CACHE_PROVIDER(self->cache),
	                                   hash, source_path)) {
		gchar *cached = crispy_cache_provider_get_path(
			CRISPY_CACHE_PROVIDER(self->cache), hash);
		g_debug("pod-config-compiler: cache hit for %s", source_path);
		return cached;
	}

	/* Cache miss — compile */
	so_path = crispy_cache_provider_get_path(
		CRISPY_CACHE_PROVIDER(self->cache), hash);

	g_debug("pod-config-compiler: compiling %s -> %s", source_path, so_path);

	ok = crispy_compiler_compile_shared(
		CRISPY_COMPILER(self->gcc),
		source_path, so_path,
		extra_flags, error);
	if (!ok)
		return NULL;

	return g_steal_pointer(&so_path);
}

/* ------------------------------------------------------------------ */
/* Load and apply                                                      */
/* ------------------------------------------------------------------ */

/**
 * PodConfigInitFunc:
 *
 * Signature of the pod_config_init() symbol exported by compiled
 * config shared objects.
 */
typedef gboolean (*PodConfigInitFunc)(void);

gboolean
pod_config_compiler_load_and_apply(PodConfigCompiler  *self,
                                   const gchar        *so_path,
                                   GError            **error)
{
	GModule           *module;
	PodConfigInitFunc  init_func;
	gboolean           result;

	g_return_val_if_fail(POD_IS_CONFIG_COMPILER(self), FALSE);
	g_return_val_if_fail(so_path != NULL, FALSE);

	module = g_module_open(so_path, G_MODULE_BIND_LOCAL);
	if (module == NULL) {
		g_set_error(error, POD_ERROR, POD_ERROR_CONFIG_COMPILE,
		            "Failed to load compiled config '%s': %s",
		            so_path, g_module_error());
		return FALSE;
	}

	if (!g_module_symbol(module, "pod_config_init",
	                     (gpointer *)&init_func)) {
		g_set_error(error, POD_ERROR, POD_ERROR_CONFIG_COMPILE,
		            "Compiled config '%s' has no pod_config_init symbol: %s",
		            so_path, g_module_error());
		g_module_close(module);
		return FALSE;
	}

	g_debug("pod-config-compiler: applying config from %s", so_path);

	result = init_func();
	if (!result) {
		g_set_error(error, POD_ERROR, POD_ERROR_CONFIG_COMPILE,
		            "pod_config_init() from '%s' returned FALSE",
		            so_path);
		g_module_close(module);
		return FALSE;
	}

	/*
	 * Keep the module loaded — the config may reference string
	 * literals from the .so's .rodata section.  We intentionally
	 * do NOT call g_module_close() here.
	 */
	g_module_make_resident(module);

	return TRUE;
}

/* ------------------------------------------------------------------ */
/* Compile + load + apply convenience                                  */
/* ------------------------------------------------------------------ */

gboolean
pod_config_compiler_compile_and_apply(PodConfigCompiler  *self,
                                      const gchar        *source_path,
                                      GError            **error)
{
	g_autofree gchar *so_path = NULL;

	g_return_val_if_fail(POD_IS_CONFIG_COMPILER(self), FALSE);
	g_return_val_if_fail(source_path != NULL, FALSE);

	so_path = pod_config_compiler_compile(self, source_path, FALSE, error);
	if (so_path == NULL)
		return FALSE;

	return pod_config_compiler_load_and_apply(self, so_path, error);
}
