/*
 * pod-ai-vision-module.c - AI image description/detection handler module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of podomation.
 *
 * Handler-only module for vision/multimodal tasks.  Provides two handlers:
 *
 *   describe(image, [prompt])  — describe the contents of an image file
 *   detect(image, what)        — detect whether something is present in an image
 *
 * LIMITATION: The bundled ai-glib does not (yet) expose a public API for
 * attaching image data to a chat message (AI_CONTENT_TYPE_IMAGE exists in
 * the enum, but there is no public AiImageContent class or
 * ai_message_add_image() function in the model headers).  Both handlers
 * therefore degrade gracefully: they log a warning and return FALSE.  The
 * module still loads correctly and all introspection (list-modules,
 * help-module, validate) works fine.  When ai-glib gains a multimodal
 * input API, the stub bodies below can be replaced without touching the
 * rest of the codebase.
 *
 * Constructor:
 *   pod v = ai_vision->new([provider], [model], [api_key]);
 */

#include <podomation.h>
#include <ai-glib.h>

#include "pod-ai-vision-module.h"

/* ------------------------------------------------------------------ */
/* Private state                                                        */
/* ------------------------------------------------------------------ */

struct _PodAiVisionModule
{
    PodModule  parent_instance;

    gchar     *provider_name;
    gchar     *model;
    gchar     *api_key;
};

/* ------------------------------------------------------------------ */
/* Forward declarations                                                 */
/* ------------------------------------------------------------------ */

static void pod_ai_vision_module_event_handler_init(PodEventHandlerInterface *iface);

/* ------------------------------------------------------------------ */
/* GObject type registration                                           */
/* ------------------------------------------------------------------ */

G_DEFINE_FINAL_TYPE_WITH_CODE(
    PodAiVisionModule, pod_ai_vision_module, POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE(POD_TYPE_EVENT_HANDLER,
                          pod_ai_vision_module_event_handler_init))

/* ------------------------------------------------------------------ */
/* PodEventHandler interface                                           */
/* ------------------------------------------------------------------ */

static const gchar *vision_handler_names[] = { "describe", "detect", NULL };

static const PodHandlerParamInfo describe_params[] =
{
    { "image",  "string", "Path to the image file (required)",              TRUE  },
    { "prompt", "string", "Vision prompt (optional, default: Describe this image.)", FALSE }
};

static const PodHandlerParamInfo detect_params[] =
{
    { "image", "string", "Path to the image file (required)",                          TRUE  },
    { "what",  "string", "What to detect, pipe-separated (required), e.g. \"a person|a package\"", TRUE }
};

static const PodHandlerReturnInfo describe_return_fields[] =
{
    { "description", "string",  "Image description text"                    },
    { "image",       "string",  "The image path that was analyzed"          }
};

static const PodHandlerReturnInfo detect_return_fields[] =
{
    { "detected", "string",  "\"true\" if target was detected, else \"false\"" },
    { "label",    "string",  "Which detected item matched (if any)"             },
    { "image",    "string",  "The image path that was analyzed"                 }
};

static const gchar *const *
vision_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return vision_handler_names;
}

static const PodHandlerParamInfo *
vision_get_handler_params(PodEventHandler *self,
                          const gchar     *handler_name,
                          guint           *n_params)
{
    (void)self;
    if (g_strcmp0(handler_name, "describe") == 0)
    {
        *n_params = G_N_ELEMENTS(describe_params);
        return describe_params;
    }
    if (g_strcmp0(handler_name, "detect") == 0)
    {
        *n_params = G_N_ELEMENTS(detect_params);
        return detect_params;
    }
    *n_params = 0;
    return NULL;
}

static const PodHandlerReturnInfo *
vision_get_handler_return_fields(PodEventHandler *self,
                                 const gchar     *handler_name,
                                 guint           *n_fields)
{
    (void)self;
    if (g_strcmp0(handler_name, "describe") == 0)
    {
        *n_fields = G_N_ELEMENTS(describe_return_fields);
        return describe_return_fields;
    }
    if (g_strcmp0(handler_name, "detect") == 0)
    {
        *n_fields = G_N_ELEMENTS(detect_return_fields);
        return detect_return_fields;
    }
    *n_fields = 0;
    return NULL;
}

static gboolean
vision_handle_event(PodEventHandler  *handler,
                    const gchar      *event_name,
                    GVariant         *event_data,
                    GVariant         *params,
                    GVariant        **result)
{
    (void)handler;
    (void)event_data;
    (void)params;

    if (g_strcmp0(event_name, "describe") != 0 &&
        g_strcmp0(event_name, "detect") != 0)
    {
        g_warning("ai_vision: unknown handler '%s'", event_name);
        if (result != NULL) *result = NULL;
        return FALSE;
    }

    /*
     * Multimodal input (image → LLM) is not yet supported by the bundled
     * ai-glib.  The library defines AI_CONTENT_TYPE_IMAGE in its enum but
     * provides no public API to attach image bytes to an AiMessage
     * (AiImageContent is absent from the public model headers).
     *
     * When ai-glib adds a multimodal input API (e.g. an AiImageContent
     * class and ai_message_add_image_block()), this stub can be replaced
     * with a real implementation that:
     *   1. Reads the file with g_file_get_contents()
     *   2. Base64-encodes it with g_base64_encode()
     *   3. Attaches it to an AiMessage via the new API
     *   4. Calls ai_provider_chat_async() / ai_client_chat_sync()
     */
    g_warning("ai_vision: multimodal not supported by this ai-glib build; "
              "handler '%s' requires an AiImageContent API that is not yet "
              "available", event_name);

    if (result != NULL) *result = NULL;
    return FALSE;
}

static void
pod_ai_vision_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event              = vision_handle_event;
    iface->get_supported_handlers    = vision_get_supported_handlers;
    iface->get_handler_params        = vision_get_handler_params;
    iface->get_handler_return_fields = vision_get_handler_return_fields;
    iface->handle_event_async        = NULL;
    iface->handle_event_finish       = NULL;
}

/* ------------------------------------------------------------------ */
/* PodModule vtable                                                     */
/* ------------------------------------------------------------------ */

static gboolean
pod_ai_vision_module_activate(PodModule *module)
{
    (void)module;
    return TRUE;
}

static void
pod_ai_vision_module_deactivate(PodModule *module)
{
    (void)module;
}

static const gchar *
pod_ai_vision_module_get_name(PodModule *module)
{
    (void)module;
    return "ai_vision";
}

static const gchar *
pod_ai_vision_module_get_description(PodModule *module)
{
    (void)module;
    return "AI image description and detection handler (vision/multimodal)";
}

static void
pod_ai_vision_module_configure(PodModule *module,
                               gpointer   config)
{
    (void)module;
    (void)config;
}

static const gchar *
pod_ai_vision_module_get_config_example(PodModule *module)
{
    (void)module;
    return
        "  # ai_vision has no module-level config section.\n"
        "  # Pass provider/model/api_key as constructor args:\n"
        "  #   pod v = ai_vision->new(\"claude\", \"claude-sonnet-4-6\");\n"
        "  # NOTE: requires a multimodal-capable provider and ai-glib\n"
        "  #       multimodal input API support (not yet available).\n";
}

static const gchar *
pod_ai_vision_module_get_help(PodModule *module)
{
    (void)module;
    return
        "ROLE\n"
        "  Handler\n"
        "\n"
        "DSL NAME\n"
        "  ai_vision\n"
        "\n"
        "CONSTRUCTOR\n"
        "  new([provider], [model], [api_key])\n"
        "    provider (string, optional): claude (default), openai, gemini,\n"
        "             grok, ollama — must be a multimodal-capable model\n"
        "    model    (string, optional): provider-specific vision model, e.g.\n"
        "             \"claude-sonnet-4-6\" (claude),\n"
        "             \"gpt-4o\" (openai),\n"
        "             \"gemini-2.5-flash\" (gemini)\n"
        "    api_key  (string, optional): API key; falls back to the\n"
        "             standard environment variable for the provider:\n"
        "             ANTHROPIC_API_KEY / CLAUDE_API_KEY (claude)\n"
        "             OPENAI_API_KEY (openai)\n"
        "             GEMINI_API_KEY (gemini)\n"
        "             XAI_API_KEY / GROK_API_KEY (grok)\n"
        "\n"
        "BACKEND\n"
        "  Intended to use ai-glib's chat API with an image content block\n"
        "  attached to the user message.  Implementation requires ai-glib\n"
        "  to expose a public multimodal input API (AiImageContent class\n"
        "  + ai_message_add_image_block() or equivalent).\n"
        "\n"
        "HANDLERS\n"
        "  describe(image, [prompt])\n"
        "    Describe the contents of an image file.\n"
        "    image  (string, required): absolute or relative path to the image\n"
        "    prompt (string, optional): custom vision prompt\n"
        "           (default: \"Describe this image.\")\n"
        "    Returns: a{sv}\n"
        "      description (string): image description text\n"
        "      image       (string): path to the analyzed image\n"
        "\n"
        "  detect(image, what)\n"
        "    Detect whether specific subjects are present in an image.\n"
        "    image (string, required): path to the image file\n"
        "    what  (string, required): pipe-separated detection targets,\n"
        "          e.g. \"a person|a package\"\n"
        "    Returns: a{sv}\n"
        "      detected (string): \"true\" if any target was found, \"false\" otherwise\n"
        "      label    (string): which item matched (if any)\n"
        "      image    (string): path to the analyzed image\n"
        "\n"
        "EXAMPLES\n"
        "  # Describe new images in a watched directory\n"
        "  pod watcher = inotify->new(\"/mnt/camera/frames\");\n"
        "  pod vis     = ai_vision->new();\n"
        "  res d := watcher->on_create\n"
        "    => ai_vision->describe(\"{event->path}\");\n"
        "  watcher->on_create\n"
        "    => log->write_info(\"Image: {d->description}\");\n"
        "\n"
        "  # Detect intruders and alert\n"
        "  res det := watcher->on_create\n"
        "    => ai_vision->detect(\"{event->path}\", \"a person|a vehicle\");\n"
        "  det->detected == \"true\"\n"
        "    => gotify->send_message(\"Detected: {det->label}\",\n"
        "                           \"title: Security Alert\", \"priority: 9\");\n"
        "\n"
        "NOTES\n"
        "  - CURRENT LIMITATION: The bundled ai-glib does not yet expose a\n"
        "    public API for attaching image bytes to a chat message. Both\n"
        "    describe() and detect() will log a warning and return FALSE\n"
        "    until ai-glib adds an AiImageContent (multimodal input) class.\n"
        "    The module loads correctly and all introspection works.\n"
        "  - Requires a multimodal-capable provider and model (e.g.\n"
        "    claude-sonnet-4-6, gpt-4o, gemini-2.5-flash).\n"
        "  - Ollama supports vision with llava and similar models.\n";
}

/* ------------------------------------------------------------------ */
/* Constructor param introspection                                      */
/* ------------------------------------------------------------------ */

static const PodConstructorParamInfo vision_ctor_params[] =
{
    { "provider", "string", "Provider name: claude (default), openai, gemini, grok, ollama", FALSE },
    { "model",    "string", "Multimodal-capable model name",                                 FALSE },
    { "api_key",  "string", "API key (falls back to standard environment variable)",         FALSE }
};

static const PodConstructorParamInfo *
pod_ai_vision_module_get_constructor_params(PodModule *self,
                                            guint     *n_params)
{
    (void)self;
    *n_params = G_N_ELEMENTS(vision_ctor_params);
    return vision_ctor_params;
}

/* ------------------------------------------------------------------ */
/* create_instance                                                      */
/* ------------------------------------------------------------------ */

static PodModule *
pod_ai_vision_module_create_instance(PodModule   *module,
                                     const gchar *constructor_name,
                                     GPtrArray   *constructor_args)
{
    PodAiVisionModule *tmpl = POD_AI_VISION_MODULE(module);
    PodAiVisionModule *inst;

    (void)constructor_name;

    inst = g_object_new(POD_TYPE_AI_VISION_MODULE, NULL);

    g_free(inst->provider_name);
    inst->provider_name = g_strdup(tmpl->provider_name);
    inst->model         = g_strdup(tmpl->model);
    inst->api_key       = g_strdup(tmpl->api_key);

    if (constructor_args != NULL)
    {
        const gchar *arg0;
        const gchar *arg1;
        const gchar *arg2;

        arg0 = (constructor_args->len > 0)
               ? (const gchar *)g_ptr_array_index(constructor_args, 0)
               : NULL;
        arg1 = (constructor_args->len > 1)
               ? (const gchar *)g_ptr_array_index(constructor_args, 1)
               : NULL;
        arg2 = (constructor_args->len > 2)
               ? (const gchar *)g_ptr_array_index(constructor_args, 2)
               : NULL;

        if (arg0 != NULL && arg0[0] != '\0')
        {
            g_free(inst->provider_name);
            inst->provider_name = g_strdup(arg0);
        }
        if (arg1 != NULL && arg1[0] != '\0')
        {
            g_free(inst->model);
            inst->model = g_strdup(arg1);
        }
        if (arg2 != NULL && arg2[0] != '\0')
        {
            g_free(inst->api_key);
            inst->api_key = g_strdup(arg2);
        }
    }

    return POD_MODULE(inst);
}

/* ------------------------------------------------------------------ */
/* GObject lifecycle                                                    */
/* ------------------------------------------------------------------ */

static void
pod_ai_vision_module_finalize(GObject *object)
{
    PodAiVisionModule *self = POD_AI_VISION_MODULE(object);

    g_free(self->provider_name);
    g_free(self->model);
    g_free(self->api_key);

    G_OBJECT_CLASS(pod_ai_vision_module_parent_class)->finalize(object);
}

/* ------------------------------------------------------------------ */
/* Class and instance init                                              */
/* ------------------------------------------------------------------ */

static void
pod_ai_vision_module_class_init(PodAiVisionModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS(klass);
    PodModuleClass *module_class = POD_MODULE_CLASS(klass);

    object_class->finalize = pod_ai_vision_module_finalize;

    module_class->activate               = pod_ai_vision_module_activate;
    module_class->deactivate             = pod_ai_vision_module_deactivate;
    module_class->get_name               = pod_ai_vision_module_get_name;
    module_class->get_description        = pod_ai_vision_module_get_description;
    module_class->configure              = pod_ai_vision_module_configure;
    module_class->get_config_example     = pod_ai_vision_module_get_config_example;
    module_class->get_help               = pod_ai_vision_module_get_help;
    module_class->create_instance        = pod_ai_vision_module_create_instance;
    module_class->get_constructor_params = pod_ai_vision_module_get_constructor_params;
}

static void
pod_ai_vision_module_init(PodAiVisionModule *self)
{
    self->provider_name = g_strdup("claude");
    self->model         = NULL;
    self->api_key       = NULL;
}

/* ------------------------------------------------------------------ */
/* Module entry point                                                   */
/* ------------------------------------------------------------------ */

/*
 * Stamps this .so with the module ABI it was compiled against, so an
 * engine loading a stale copy of it can refuse rather than register a
 * GType whose class struct is a different shape.
 */
POD_MODULE_DECLARE_ABI()

G_MODULE_EXPORT GType
pod_module_register(void)
{
    return POD_TYPE_AI_VISION_MODULE;
}
