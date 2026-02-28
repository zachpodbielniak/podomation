/*
 * pod-engine.c - Main orchestrator for podomation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */


#include <glib-unix.h>

#include "pod-engine.h"
#include "pod-pod.h"
#include "pod-binding.h"
#include "pod-enums.h"
#include "pod-error.h"
#include "config/pod-config.h"
#include "module/pod-module.h"
#include "module/pod-module-manager.h"
#include "interfaces/pod-event-source.h"
#include "interfaces/pod-event-handler.h"
#include "interfaces/pod-lifecycle-hook.h"
#include "dsl/pod-dsl-parser.h"
#include "pod-interpolation.h"

/**
 * SECTION:pod-engine
 * @title: PodEngine
 * @short_description: Main orchestrator
 *
 * #PodEngine is the central orchestrator for a podomation system.
 * It owns the configuration, module manager, DSL parser, and the
 * collection of pods. It ties all subsystems together and runs the
 * GLib main loop to process events.
 *
 * Typical usage:
 *
 * |[<!-- language="C" -->
 * PodEngine *engine = pod_engine_new();
 *
 * if (!pod_engine_load_config(engine, NULL, NULL, &error))
 *     g_error("Config: %s", error->message);
 *
 * if (!pod_engine_load_modules(engine, &error))
 *     g_error("Modules: %s", error->message);
 *
 * const gchar *dsl = pod_config_get_pods_dsl(pod_engine_get_config(engine));
 * if (dsl != NULL && !pod_engine_parse_dsl(engine, dsl, &error))
 *     g_error("DSL: %s", error->message);
 *
 * if (!pod_engine_start(engine, &error))
 *     g_error("Start: %s", error->message);
 *
 * g_object_unref(engine);
 * ]|
 */

struct _PodEngine
{
    GObject           parent_instance;

    PodConfig        *config;
    PodModuleManager *module_manager;
    PodDslParser     *dsl_parser;
    GMainLoop        *main_loop;
    PodEngineState    state;
    GPtrArray        *pods;          /* GPtrArray of PodPod* */
    GHashTable       *pods_by_name;  /* name -> PodPod* (weak refs) */
    GPtrArray        *pod_instances; /* per-pod source module instances (owned) */
};

G_DEFINE_FINAL_TYPE(PodEngine, pod_engine, G_TYPE_OBJECT)

enum
{
    PROP_0,
    PROP_STATE,
    N_PROPERTIES
};

static GParamSpec *engine_properties[N_PROPERTIES] = { NULL };

enum
{
    SIGNAL_POD_CREATED,
    SIGNAL_ENGINE_STARTED,
    SIGNAL_ENGINE_STOPPED,
    N_SIGNALS
};

static guint engine_signals[N_SIGNALS] = { 0 };

/* --- Internal helpers --- */

/**
 * pod_engine_set_state:
 *
 * Internal helper to transition the engine state and notify.
 */
static void
pod_engine_set_state(PodEngine      *self,
                     PodEngineState  new_state)
{
    if (self->state == new_state)
        return;

    self->state = new_state;
    g_object_notify_by_pspec(G_OBJECT(self), engine_properties[PROP_STATE]);
}

/**
 * pod_engine_call_lifecycle_hooks_start:
 *
 * Iterates all modules that implement PodLifecycleHook and calls
 * on_engine_start on each.
 */
static void
pod_engine_call_lifecycle_hooks_start(PodEngine *self)
{
    GList *modules;
    GList *l;

    modules = pod_module_manager_list_modules(self->module_manager);

    for (l = modules; l != NULL; l = l->next)
    {
        PodModule *module = POD_MODULE(l->data);

        if (POD_IS_LIFECYCLE_HOOK(module))
            pod_lifecycle_hook_on_engine_start(POD_LIFECYCLE_HOOK(module));
    }

    g_list_free(modules);
}

/**
 * pod_engine_call_lifecycle_hooks_stop:
 *
 * Iterates all modules that implement PodLifecycleHook and calls
 * on_engine_stop on each.
 */
static void
pod_engine_call_lifecycle_hooks_stop(PodEngine *self)
{
    GList *modules;
    GList *l;

    modules = pod_module_manager_list_modules(self->module_manager);

    for (l = modules; l != NULL; l = l->next)
    {
        PodModule *module = POD_MODULE(l->data);

        if (POD_IS_LIFECYCLE_HOOK(module))
            pod_lifecycle_hook_on_engine_stop(POD_LIFECYCLE_HOOK(module));
    }

    g_list_free(modules);
}

/**
 * on_event_fired_cb:
 *
 * Signal handler connected to each PodEventSource's "event-fired" signal.
 * Dispatches the event to all matching bindings across all pods that use
 * the given source module.
 */
static void
on_event_fired_cb(PodEventSource *source,
                  const gchar    *event_name,
                  GVariant       *event_data,
                  gpointer        user_data)
{
    PodEngine *self = POD_ENGINE(user_data);
    guint      i;

    for (i = 0; i < self->pods->len; i++)
    {
        PodPod     *pod;
        PodModule  *pod_source;
        GPtrArray  *bindings;
        GHashTable *result_scope;
        guint       j;

        pod = g_ptr_array_index(self->pods, i);
        pod_source = pod_pod_get_source(pod);

        /* Only dispatch to pods whose source matches this event source */
        if (pod_source == NULL ||
            pod_source != POD_MODULE(source))
        {
            continue;
        }

        bindings = pod_pod_get_bindings(pod);

        /* Create per-pod result scope for this event dispatch */
        result_scope = g_hash_table_new_full(g_str_hash, g_str_equal,
                                              g_free,
                                              (GDestroyNotify)g_variant_unref);

        for (j = 0; j < bindings->len; j++)
        {
            PodBinding  *binding;
            PodModule   *handler;
            GVariant    *params;
            GVariant    *result = NULL;
            const gchar *result_name;

            binding = g_ptr_array_index(bindings, j);

            /* Match on event name */
            if (g_strcmp0(pod_binding_get_event_name(binding),
                          event_name) != 0)
            {
                continue;
            }

            handler = pod_binding_get_handler(binding);
            if (handler == NULL)
            {
                g_warning("pod-engine: binding for event '%s' has no "
                          "resolved handler module", event_name);
                continue;
            }

            if (!POD_IS_EVENT_HANDLER(handler))
            {
                g_warning("pod-engine: handler module '%s' does not "
                          "implement PodEventHandler",
                          pod_module_get_name(handler));
                continue;
            }

            /* Convert handler_args (GPtrArray of gchar*) to GVariant tuple,
             * interpolating any {name->prop} expressions against result_scope */
            params = NULL;
            {
                GPtrArray *args = pod_binding_get_handler_args(binding);
                if (args != NULL && args->len > 0)
                {
                    GVariant **children;
                    guint      k;

                    children = g_new(GVariant *, args->len);
                    for (k = 0; k < args->len; k++)
                    {
                        const gchar *raw_arg;
                        gchar       *interpolated;

                        raw_arg = (const gchar *)g_ptr_array_index(args, k);
                        interpolated = pod_interpolate_string(raw_arg,
                                                               result_scope);
                        children[k] = g_variant_new_string(interpolated);
                        g_free(interpolated);
                    }
                    params = g_variant_new_tuple(children, args->len);
                    g_free(children);
                }
            }

            /*
             * Pass the handler function name (e.g. "StringLine") rather
             * than the source event name ("OnTick") — handler modules
             * dispatch on their own function names.
             *
             * If this binding has a result_name, capture the handler's
             * result for use by later bindings.
             */
            result_name = pod_binding_get_result_name(binding);

            pod_event_handler_handle_event(
                POD_EVENT_HANDLER(handler),
                pod_binding_get_handler_func_name(binding),
                event_data,
                params,
                result_name != NULL ? &result : NULL);

            if (params != NULL)
                g_variant_unref(params);

            /* Store captured result in scope */
            if (result_name != NULL && result != NULL)
            {
                g_hash_table_insert(result_scope,
                                    g_strdup(result_name),
                                    g_variant_ref_sink(result));
            }
        }

        g_hash_table_unref(result_scope);
    }
}

/**
 * on_unix_signal_cb:
 *
 * Signal handler for SIGINT and SIGTERM. Calls pod_engine_stop().
 */
static gboolean
on_unix_signal_cb(gpointer user_data)
{
    PodEngine *self = POD_ENGINE(user_data);

    g_message("pod-engine: received termination signal, stopping...");
    pod_engine_stop(self);

    return G_SOURCE_REMOVE;
}

/* --- GObject overrides --- */

static void
pod_engine_get_property(GObject    *object,
                        guint       prop_id,
                        GValue     *value,
                        GParamSpec *pspec)
{
    PodEngine *self = POD_ENGINE(object);

    switch (prop_id)
    {
    case PROP_STATE:
        g_value_set_enum(value, self->state);
        break;
    default:
        G_OBJECT_WARN_INVALID_PROPERTY_ID(object, prop_id, pspec);
        break;
    }
}

static void
pod_engine_dispose(GObject *object)
{
    PodEngine *self = POD_ENGINE(object);

    /* Stop the engine if still running */
    if (self->state == POD_ENGINE_STATE_RUNNING)
        pod_engine_stop(self);

    g_clear_object(&self->config);
    g_clear_object(&self->module_manager);
    g_clear_object(&self->dsl_parser);

    if (self->main_loop != NULL)
    {
        g_main_loop_unref(self->main_loop);
        self->main_loop = NULL;
    }

    g_clear_pointer(&self->pods, g_ptr_array_unref);
    g_clear_pointer(&self->pods_by_name, g_hash_table_unref);
    g_clear_pointer(&self->pod_instances, g_ptr_array_unref);

    G_OBJECT_CLASS(pod_engine_parent_class)->dispose(object);
}

/* --- Class and instance init --- */

static void
pod_engine_class_init(PodEngineClass *klass)
{
    GObjectClass *object_class = G_OBJECT_CLASS(klass);

    object_class->get_property = pod_engine_get_property;
    object_class->dispose      = pod_engine_dispose;

    /**
     * PodEngine:state:
     *
     * The current lifecycle state of the engine.
     */
    engine_properties[PROP_STATE] =
        g_param_spec_enum("state",
                          "State",
                          "The current engine lifecycle state",
                          POD_TYPE_ENGINE_STATE,
                          POD_ENGINE_STATE_IDLE,
                          G_PARAM_READABLE |
                          G_PARAM_STATIC_STRINGS);

    g_object_class_install_properties(object_class, N_PROPERTIES,
                                      engine_properties);

    /**
     * PodEngine::pod-created:
     * @engine: the #PodEngine that created the pod
     * @pod: the newly created #PodPod
     *
     * Emitted when a new pod is created during DSL parsing.
     */
    engine_signals[SIGNAL_POD_CREATED] =
        g_signal_new("pod-created",
                     G_TYPE_FROM_CLASS(klass),
                     G_SIGNAL_RUN_LAST,
                     0,
                     NULL, NULL,
                     NULL,
                     G_TYPE_NONE,
                     1,
                     POD_TYPE_POD);

    /**
     * PodEngine::engine-started:
     * @engine: the #PodEngine
     *
     * Emitted after the engine has transitioned to the running state
     * and all event sources have been started.
     */
    engine_signals[SIGNAL_ENGINE_STARTED] =
        g_signal_new("engine-started",
                     G_TYPE_FROM_CLASS(klass),
                     G_SIGNAL_RUN_LAST,
                     0,
                     NULL, NULL,
                     NULL,
                     G_TYPE_NONE,
                     0);

    /**
     * PodEngine::engine-stopped:
     * @engine: the #PodEngine
     *
     * Emitted after the engine has fully stopped and all event sources
     * and modules have been deactivated.
     */
    engine_signals[SIGNAL_ENGINE_STOPPED] =
        g_signal_new("engine-stopped",
                     G_TYPE_FROM_CLASS(klass),
                     G_SIGNAL_RUN_LAST,
                     0,
                     NULL, NULL,
                     NULL,
                     G_TYPE_NONE,
                     0);
}

static void
pod_engine_init(PodEngine *self)
{
    self->config         = pod_config_new();
    self->module_manager = pod_module_manager_new();
    self->dsl_parser     = pod_dsl_parser_new();
    self->main_loop      = NULL;
    self->state          = POD_ENGINE_STATE_IDLE;
    self->pods           = g_ptr_array_new_with_free_func(g_object_unref);
    self->pods_by_name   = g_hash_table_new_full(g_str_hash,
                                                  g_str_equal,
                                                  NULL,    /* keys are borrowed from PodPod */
                                                  NULL);   /* values are weak refs */
    self->pod_instances  = g_ptr_array_new_with_free_func(g_object_unref);
}

/* --- Public API --- */

PodEngine *
pod_engine_new(void)
{
    return g_object_new(POD_TYPE_ENGINE, NULL);
}

/* --- Configuration --- */

gboolean
pod_engine_load_config(PodEngine   *self,
                       const gchar *yaml_path,
                       const gchar *c_config_path,
                       GError     **error)
{
    gchar *discovered_yaml = NULL;

    g_return_val_if_fail(POD_IS_ENGINE(self), FALSE);

    /* Step 1: Load YAML configuration */
    if (yaml_path != NULL)
    {
        if (!pod_config_load_from_file(self->config, yaml_path, error))
            return FALSE;
    }
    else
    {
        discovered_yaml = pod_config_find_yaml_config();
        if (discovered_yaml != NULL)
        {
            gboolean ok;

            ok = pod_config_load_from_file(self->config,
                                            discovered_yaml,
                                            error);
            g_free(discovered_yaml);

            if (!ok)
                return FALSE;
        }
        /* No YAML found is not an error; we proceed with defaults */
    }

    /*
     * Step 2: Compiled C configuration
     *
     * If a c_config_path is provided, or if we can discover one,
     * compile and apply it. This is a future extension point.
     * For now, we simply note the path. The PodConfigCompiler API
     * (config/pod-config-compiler.h) will handle compilation when
     * it is implemented.
     */
    (void)c_config_path;

    return TRUE;
}

PodConfig *
pod_engine_get_config(PodEngine *self)
{
    g_return_val_if_fail(POD_IS_ENGINE(self), NULL);
    return self->config;
}

/* --- Module management --- */

gboolean
pod_engine_load_modules(PodEngine  *self,
                        GError    **error)
{
    const gchar *const *paths;

    g_return_val_if_fail(POD_IS_ENGINE(self), FALSE);

    paths = pod_config_get_module_paths(self->config);

    if (paths != NULL)
        pod_module_manager_load_from_paths(self->module_manager, paths);

    /* Configure all loaded modules with the engine's config */
    pod_module_manager_configure_all(self->module_manager, self->config);

    (void)error;

    return TRUE;
}

PodModuleManager *
pod_engine_get_module_manager(PodEngine *self)
{
    g_return_val_if_fail(POD_IS_ENGINE(self), NULL);
    return self->module_manager;
}

/* --- DSL processing --- */

gboolean
pod_engine_parse_dsl(PodEngine   *self,
                     const gchar *dsl_text,
                     GError     **error)
{
    PodDslProgram *program;
    guint          i;

    g_return_val_if_fail(POD_IS_ENGINE(self), FALSE);
    g_return_val_if_fail(dsl_text != NULL, FALSE);

    /* Step 1: Parse the DSL text */
    program = pod_dsl_parser_parse(self->dsl_parser, dsl_text, error);
    if (program == NULL)
        return FALSE;

    /* Step 2: Create PodPod objects from pod declarations */
    for (i = 0; i < program->pod_decls->len; i++)
    {
        PodDslPodDecl *decl;
        PodPod        *pod;

        decl = g_ptr_array_index(program->pod_decls, i);

        pod = pod_pod_new(decl->pod_name,
                          decl->module_name,
                          decl->constructor_name,
                          decl->args);

        /* Add to our arrays */
        g_ptr_array_add(self->pods, pod);
        g_hash_table_insert(self->pods_by_name,
                            (gchar *)pod_pod_get_name(pod),
                            pod);

        /* Emit the pod-created signal */
        g_signal_emit(self, engine_signals[SIGNAL_POD_CREATED], 0, pod);
    }

    /* Step 3: Create PodBinding objects and attach to pods */
    for (i = 0; i < program->bindings->len; i++)
    {
        PodDslBinding *dsl_binding;
        PodPod        *pod;
        PodBinding    *binding;

        dsl_binding = g_ptr_array_index(program->bindings, i);

        /* Find the pod this binding references */
        pod = g_hash_table_lookup(self->pods_by_name,
                                  dsl_binding->pod_name);
        if (pod == NULL)
        {
            g_set_error(error,
                        POD_ERROR,
                        POD_ERROR_DSL_INVALID_BINDING,
                        "Binding references unknown pod '%s'",
                        dsl_binding->pod_name);
            pod_dsl_program_free(program);
            return FALSE;
        }

        binding = pod_binding_new(dsl_binding->event_name,
                                  dsl_binding->module_name,
                                  dsl_binding->handler_name,
                                  dsl_binding->args);

        if (dsl_binding->result_name != NULL)
            pod_binding_set_result_name(binding, dsl_binding->result_name);

        pod_pod_add_binding(pod, binding);
        g_object_unref(binding);
    }

    /* Step 4: Resolve module references */
    for (i = 0; i < self->pods->len; i++)
    {
        PodPod    *pod;
        PodModule *source_module;
        GPtrArray *bindings;
        guint      j;

        pod = g_ptr_array_index(self->pods, i);

        /* Resolve the source module template from the registry */
        source_module = pod_module_manager_get_module(
            self->module_manager,
            pod_pod_get_source_module_name(pod));

        if (source_module == NULL)
        {
            g_set_error(error,
                        POD_ERROR,
                        POD_ERROR_DSL_UNKNOWN_MODULE,
                        "Pod '%s' references unknown source module '%s'",
                        pod_pod_get_name(pod),
                        pod_pod_get_source_module_name(pod));
            pod_dsl_program_free(program);
            return FALSE;
        }

        /*
         * Create a per-pod instance so each pod has its own independent
         * event source (e.g. separate timer intervals). The engine owns
         * these instances via pod_instances; pod holds a weak ref only.
         */
        {
            PodModule *instance;

            instance = pod_module_create_instance(
                source_module,
                pod_pod_get_constructor_name(pod),
                pod_pod_get_constructor_args(pod));

            if (instance == NULL)
            {
                g_set_error(error,
                            POD_ERROR,
                            POD_ERROR_DSL_UNKNOWN_MODULE,
                            "Pod '%s': failed to instantiate source "
                            "module '%s'",
                            pod_pod_get_name(pod),
                            pod_pod_get_source_module_name(pod));
                pod_dsl_program_free(program);
                return FALSE;
            }

            g_ptr_array_add(self->pod_instances, instance); /* engine owns it */
            source_module = instance;
        }

        pod_pod_set_source(pod, source_module);

        /* Resolve handler modules for each binding */
        bindings = pod_pod_get_bindings(pod);
        for (j = 0; j < bindings->len; j++)
        {
            PodBinding *binding;
            PodModule  *handler_module;

            binding = g_ptr_array_index(bindings, j);

            handler_module = pod_module_manager_get_module(
                self->module_manager,
                pod_binding_get_handler_module_name(binding));

            if (handler_module == NULL)
            {
                g_set_error(error,
                            POD_ERROR,
                            POD_ERROR_DSL_UNKNOWN_MODULE,
                            "Binding in pod '%s' references unknown "
                            "handler module '%s'",
                            pod_pod_get_name(pod),
                            pod_binding_get_handler_module_name(binding));
                pod_dsl_program_free(program);
                return FALSE;
            }

            pod_binding_set_handler(binding, handler_module);
        }
    }

    pod_dsl_program_free(program);
    return TRUE;
}

/* --- Pod management --- */

PodPod *
pod_engine_get_pod(PodEngine   *self,
                   const gchar *name)
{
    g_return_val_if_fail(POD_IS_ENGINE(self), NULL);
    g_return_val_if_fail(name != NULL, NULL);

    return g_hash_table_lookup(self->pods_by_name, name);
}

GPtrArray *
pod_engine_get_pods(PodEngine *self)
{
    g_return_val_if_fail(POD_IS_ENGINE(self), NULL);
    return self->pods;
}

/* --- Lifecycle --- */

gboolean
pod_engine_start(PodEngine  *self,
                 GError    **error)
{
    GMainContext *context;
    guint         i;

    g_return_val_if_fail(POD_IS_ENGINE(self), FALSE);

    if (self->state != POD_ENGINE_STATE_IDLE)
    {
        g_set_error(error,
                    POD_ERROR,
                    POD_ERROR_ENGINE_ALREADY_RUNNING,
                    "Engine is not in IDLE state (current: %d)",
                    self->state);
        return FALSE;
    }

    /* Transition to RUNNING */
    pod_engine_set_state(self, POD_ENGINE_STATE_RUNNING);

    /* Call lifecycle hooks: on_engine_start */
    pod_engine_call_lifecycle_hooks_start(self);

    /* Start all event sources and connect event dispatch */
    context = g_main_context_default();

    for (i = 0; i < self->pods->len; i++)
    {
        PodPod    *pod;
        PodModule *source;

        pod = g_ptr_array_index(self->pods, i);
        source = pod_pod_get_source(pod);

        if (source == NULL)
            continue;

        if (!POD_IS_EVENT_SOURCE(source))
            continue;

        /* Start the event source */
        {
            GError *source_error = NULL;

            if (!pod_event_source_start(POD_EVENT_SOURCE(source),
                                         context,
                                         &source_error))
            {
                g_warning("pod-engine: failed to start event source "
                          "for pod '%s': %s",
                          pod_pod_get_name(pod),
                          source_error->message);
                g_error_free(source_error);
                continue;
            }
        }

        /* Connect event-fired signal to our dispatch handler */
        g_signal_connect(source,
                         "event-fired",
                         G_CALLBACK(on_event_fired_cb),
                         self);
    }

    /* Install SIGINT and SIGTERM handlers */
    g_unix_signal_add(SIGINT, on_unix_signal_cb, self);
    g_unix_signal_add(SIGTERM, on_unix_signal_cb, self);

    /* Emit engine-started */
    g_signal_emit(self, engine_signals[SIGNAL_ENGINE_STARTED], 0);

    /* Create and run the main loop */
    self->main_loop = g_main_loop_new(context, FALSE);
    g_main_loop_run(self->main_loop);

    return TRUE;
}

void
pod_engine_stop(PodEngine *self)
{
    guint i;

    g_return_if_fail(POD_IS_ENGINE(self));

    if (self->state != POD_ENGINE_STATE_RUNNING)
        return;

    /* Transition to SHUTTING_DOWN */
    pod_engine_set_state(self, POD_ENGINE_STATE_SHUTTING_DOWN);

    /* Stop all event sources and disconnect signals */
    for (i = 0; i < self->pods->len; i++)
    {
        PodPod    *pod;
        PodModule *source;

        pod = g_ptr_array_index(self->pods, i);
        source = pod_pod_get_source(pod);

        if (source == NULL)
            continue;

        if (!POD_IS_EVENT_SOURCE(source))
            continue;

        /* Disconnect our event handler before stopping */
        g_signal_handlers_disconnect_by_func(source,
                                              on_event_fired_cb,
                                              self);

        pod_event_source_stop(POD_EVENT_SOURCE(source));
    }

    /* Deactivate all modules */
    pod_module_manager_deactivate_all(self->module_manager);

    /* Call lifecycle hooks: on_engine_stop */
    pod_engine_call_lifecycle_hooks_stop(self);

    /* Quit the main loop */
    if (self->main_loop != NULL && g_main_loop_is_running(self->main_loop))
        g_main_loop_quit(self->main_loop);

    /* Transition to STOPPED */
    pod_engine_set_state(self, POD_ENGINE_STATE_STOPPED);

    /* Emit engine-stopped */
    g_signal_emit(self, engine_signals[SIGNAL_ENGINE_STOPPED], 0);
}

gboolean
pod_engine_is_running(PodEngine *self)
{
    g_return_val_if_fail(POD_IS_ENGINE(self), FALSE);
    return self->state == POD_ENGINE_STATE_RUNNING;
}

PodEngineState
pod_engine_get_state(PodEngine *self)
{
    g_return_val_if_fail(POD_IS_ENGINE(self), POD_ENGINE_STATE_IDLE);
    return self->state;
}
