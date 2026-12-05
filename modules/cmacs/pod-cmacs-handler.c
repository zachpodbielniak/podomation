/*
 * pod-cmacs-handler.c - cmacs PodEventHandler implementation
 *
 * Dispatches Podomation handler calls to cmacs D-Bus methods, driven by the
 * handler descriptor table: the input tuple is built from the DSL params per the
 * method's signature, the method is called on the shared session-bus
 * connection, and the reply tuple is mapped back to a named a{sv} result. The
 * generic `call` handler reaches any method (incl. build-gated subsystems) by
 * an explicit signature; `eval` runs arbitrary Elisp.
 *
 * Shared helpers and the descriptor tables: pod-cmacs-module.c
 */

#include <podomation.h>
#include <string.h>

#include "pod-cmacs-private.h"

/* ------------------------------------------------------------------ */
/* Param reading                                                      */
/* ------------------------------------------------------------------ */

/* Read the Nth DSL param as a newly-allocated string, or NULL if absent. */
static gchar *
cmacs_param_str(GVariant *params, guint i)
{
    GVariant *c;
    gchar    *s = NULL;

    if (params == NULL || !g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE))
        return NULL;
    if (i >= g_variant_n_children(params))
        return NULL;

    c = g_variant_get_child_value(params, i);
    if (g_variant_is_of_type(c, G_VARIANT_TYPE_STRING))
        s = g_variant_dup_string(c, NULL);
    else if (g_variant_is_of_type(c, G_VARIANT_TYPE_INT32))
        s = g_strdup_printf("%d", g_variant_get_int32(c));
    else if (g_variant_is_of_type(c, G_VARIANT_TYPE_INT64))
        s = g_strdup_printf("%" G_GINT64_FORMAT, g_variant_get_int64(c));
    else if (g_variant_is_of_type(c, G_VARIANT_TYPE_BOOLEAN))
        s = g_strdup(g_variant_get_boolean(c) ? "true" : "false");
    else
        s = g_variant_print(c, FALSE);
    g_variant_unref(c);

    return s;
}

static gboolean
cmacs_str_to_bool(const gchar *s)
{
    if (s == NULL)
        return FALSE;
    return g_ascii_strcasecmp(s, "true") == 0 ||
           g_ascii_strcasecmp(s, "1") == 0 ||
           g_ascii_strcasecmp(s, "yes") == 0 ||
           g_ascii_strcasecmp(s, "t") == 0;
}

/* ------------------------------------------------------------------ */
/* Input-tuple builders                                               */
/* ------------------------------------------------------------------ */

/* GiCall: (namespace, function, args...) -> (ss as). */
static GVariant *
cmacs_build_gi_call(GVariant *params)
{
    GPtrArray *arr;
    GVariant  *t;
    gchar     *ns;
    gchar     *func;
    guint      n;
    guint      i;

    ns   = cmacs_param_str(params, 0);
    func = cmacs_param_str(params, 1);

    arr = g_ptr_array_new_with_free_func(g_free);
    n   = (params != NULL && g_variant_is_of_type(params, G_VARIANT_TYPE_TUPLE))
              ? (guint)g_variant_n_children(params) : 0;
    for (i = 2; i < n; i++)
    {
        gchar *a = cmacs_param_str(params, i);
        g_ptr_array_add(arr, a != NULL ? a : g_strdup(""));
    }
    g_ptr_array_add(arr, NULL);

    t = g_variant_new("(ss^as)",
                      ns != NULL ? ns : "",
                      func != NULL ? func : "",
                      (gchar **)arr->pdata);

    g_ptr_array_free(arr, TRUE);
    g_free(ns);
    g_free(func);

    return t;
}

/* InsertOrg: (buffer, content, "k=v;k=v") -> (ss a{ss}). */
static GVariant *
cmacs_build_insert_org(GVariant *params)
{
    GVariantBuilder ob;
    GVariant       *t;
    gchar          *buffer;
    gchar          *content;
    gchar          *opts;

    buffer  = cmacs_param_str(params, 0);
    content = cmacs_param_str(params, 1);
    opts    = cmacs_param_str(params, 2);

    g_variant_builder_init(&ob, G_VARIANT_TYPE("a{ss}"));
    if (opts != NULL && *opts != '\0')
    {
        gchar **pairs = g_strsplit(opts, ";", -1);
        guint   i;

        for (i = 0; pairs[i] != NULL; i++)
        {
            gchar *eq = strchr(pairs[i], '=');

            if (eq != NULL)
            {
                gchar *k = g_strndup(pairs[i], (gsize)(eq - pairs[i]));
                g_strstrip(k);
                g_variant_builder_add(&ob, "{@s@s}", pod_variant_new_string_lossy(k),
                                      pod_variant_new_string_lossy(g_strstrip(eq + 1)));
                g_free(k);
            }
        }
        g_strfreev(pairs);
    }

    t = g_variant_new("(ss@a{ss})",
                      buffer != NULL ? buffer : "",
                      content != NULL ? content : "",
                      g_variant_builder_end(&ob));

    g_free(buffer);
    g_free(content);
    g_free(opts);

    return t;
}

/* Build the D-Bus input tuple for @desc from the DSL @params. Floating. */
static GVariant *
cmacs_build_input(const CmacsHandlerDesc *desc,
                  GVariant               *params)
{
    GVariantBuilder b;
    const gchar    *p;
    guint           idx = 0;

    if (g_strcmp0(desc->handler, "gi_call") == 0)
        return cmacs_build_gi_call(params);
    if (g_strcmp0(desc->handler, "insert_org") == 0)
        return cmacs_build_insert_org(params);

    g_variant_builder_init(&b, G_VARIANT_TYPE_TUPLE);
    if (desc->in_sig == NULL)
        return g_variant_builder_end(&b);

    for (p = desc->in_sig; *p != '\0'; p++)
    {
        gchar *s;

        if (*p == '(' || *p == ')')
            continue;

        s = cmacs_param_str(params, idx++);

        switch (*p)
        {
        case 's': case 'o': case 'g':
            g_variant_builder_add_value(&b,
                pod_variant_new_string_lossy(s != NULL ? s : ""));
            break;
        case 'b':
            g_variant_builder_add_value(&b,
                g_variant_new_boolean(cmacs_str_to_bool(s)));
            break;
        case 'i':
            g_variant_builder_add_value(&b,
                g_variant_new_int32(s != NULL ? (gint)g_ascii_strtoll(s, NULL, 10) : 0));
            break;
        case 'u':
            g_variant_builder_add_value(&b,
                g_variant_new_uint32(s != NULL ? (guint32)g_ascii_strtoull(s, NULL, 10) : 0));
            break;
        case 'x':
            g_variant_builder_add_value(&b,
                g_variant_new_int64(s != NULL ? g_ascii_strtoll(s, NULL, 10) : 0));
            break;
        case 't':
            g_variant_builder_add_value(&b,
                g_variant_new_uint64(s != NULL ? g_ascii_strtoull(s, NULL, 10) : 0));
            break;
        case 'd':
            g_variant_builder_add_value(&b,
                g_variant_new_double(s != NULL ? g_ascii_strtod(s, NULL) : 0.0));
            break;
        default:
            g_variant_builder_add_value(&b,
                pod_variant_new_string_lossy(s != NULL ? s : ""));
            break;
        }

        g_free(s);
    }

    return g_variant_builder_end(&b);
}

/* Map the reply tuple back to a named a{sv} per @desc->returns. Sunk. */
static GVariant *
cmacs_build_reply_result(const CmacsHandlerDesc *desc,
                         GVariant               *reply)
{
    GVariantBuilder b;
    guint           n = 0;
    guint           i;

    g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));

    if (reply != NULL && g_variant_is_of_type(reply, G_VARIANT_TYPE_TUPLE))
        n = (guint)g_variant_n_children(reply);

    for (i = 0; i < desc->n_returns && i < n; i++)
    {
        GVariant *child = g_variant_get_child_value(reply, i);
        pod_cmacs_add_sv(&b, desc->returns[i].name, child);
        g_variant_unref(child);
    }

    return g_variant_ref_sink(g_variant_builder_end(&b));
}

/* ------------------------------------------------------------------ */
/* Generic escape hatch: call(interface, method, signature, args)     */
/* ------------------------------------------------------------------ */

static gboolean
cmacs_do_generic_call(PodCmacsModule  *self,
                      GVariant        *params,
                      GVariant       **result)
{
    gchar    *iface_arg;
    gchar    *method;
    gchar    *sig;
    gchar    *args;
    gchar    *full_iface;
    GVariant *input;
    GVariant *reply;
    GError   *error = NULL;

    iface_arg = cmacs_param_str(params, 0);
    method    = cmacs_param_str(params, 1);
    sig       = cmacs_param_str(params, 2);
    args      = cmacs_param_str(params, 3);

    if (iface_arg == NULL || *iface_arg == '\0' ||
        method == NULL || *method == '\0' ||
        sig == NULL || *sig == '\0')
    {
        g_warning("cmacs: call requires interface, method and signature");
        g_free(iface_arg);
        g_free(method);
        g_free(sig);
        g_free(args);
        return FALSE;
    }

    if (strchr(iface_arg, '.') != NULL)
        full_iface = g_strdup(iface_arg);
    else
        full_iface = pod_cmacs_full_iface(iface_arg);

    if (args != NULL && *args != '\0')
        input = g_variant_parse(G_VARIANT_TYPE(sig), args, NULL, NULL, &error);
    else
        input = g_variant_ref_sink(g_variant_new_tuple(NULL, 0));

    if (input == NULL)
    {
        g_warning("cmacs: call could not parse args '%s' as %s: %s",
                  args != NULL ? args : "", sig,
                  error != NULL ? error->message : "parse error");
        g_clear_error(&error);
        g_free(iface_arg);
        g_free(method);
        g_free(sig);
        g_free(args);
        g_free(full_iface);
        return FALSE;
    }

    reply = g_dbus_connection_call_sync(self->connection,
                                        self->bus_name, CMACS_OBJECT_PATH,
                                        full_iface, method, input, NULL,
                                        G_DBUS_CALL_FLAGS_NONE, -1, NULL,
                                        &error);

    g_variant_unref(input);   /* input is owned here (parsed / ref-sunk) */
    g_free(iface_arg);
    g_free(method);
    g_free(sig);
    g_free(args);
    g_free(full_iface);

    if (reply == NULL)
    {
        g_warning("cmacs: call failed: %s",
                  error != NULL ? error->message : "unknown error");
        g_clear_error(&error);
        return FALSE;
    }

    if (result != NULL)
    {
        GVariantBuilder b;
        gchar          *printed = g_variant_print(reply, FALSE);

        g_variant_builder_init(&b, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&b, "{sv}", "result", pod_variant_new_string_lossy(printed));
        *result = g_variant_ref_sink(g_variant_builder_end(&b));
        g_free(printed);
    }

    g_variant_unref(reply);
    return TRUE;
}

/* ------------------------------------------------------------------ */
/* PodEventHandler interface                                          */
/* ------------------------------------------------------------------ */

static gboolean
pod_cmacs_module_handle_event(PodEventHandler  *handler,
                              const gchar      *event_name,
                              GVariant         *event_data,
                              GVariant         *params,
                              GVariant        **result)
{
    PodCmacsModule         *self = POD_CMACS_MODULE(handler);
    const CmacsHandlerDesc *desc;
    GDBusConnection        *conn;
    GVariant               *input;
    GVariant               *reply;
    GError                 *error = NULL;
    gchar                  *full_iface;

    (void)event_data;

    g_return_val_if_fail(event_name != NULL, FALSE);

    if (result != NULL)
        *result = NULL;

    desc = pod_cmacs_handler_lookup(event_name);
    if (desc == NULL)
    {
        g_warning("cmacs: unsupported handler '%s'", event_name);
        return FALSE;
    }

    conn = pod_cmacs_connection(self);
    if (conn == NULL)
    {
        g_warning("cmacs: no session bus connection for handler '%s'",
                  event_name);
        return FALSE;
    }

    if (g_strcmp0(desc->handler, "call") == 0)
        return cmacs_do_generic_call(self, params, result);

    full_iface = pod_cmacs_full_iface(desc->iface_suffix);
    input      = cmacs_build_input(desc, params);   /* floating; consumed */

    reply = g_dbus_connection_call_sync(conn,
                                        self->bus_name, CMACS_OBJECT_PATH,
                                        full_iface, desc->method, input, NULL,
                                        G_DBUS_CALL_FLAGS_NONE, -1, NULL,
                                        &error);

    g_free(full_iface);

    if (reply == NULL)
    {
        g_warning("cmacs: %s failed: %s", desc->method,
                  error != NULL ? error->message : "unknown error");
        g_clear_error(&error);
        return FALSE;
    }

    if (result != NULL)
        *result = cmacs_build_reply_result(desc, reply);

    g_variant_unref(reply);
    return TRUE;
}

static const gchar *const *
pod_cmacs_module_get_supported_handlers(PodEventHandler *handler)
{
    static gsize        once  = 0;
    static const gchar **names = NULL;

    (void)handler;

    if (g_once_init_enter(&once))
    {
        guint n = 0;
        guint i;

        while (cmacs_handler_table[n].handler != NULL)
            n++;
        names = g_new0(const gchar *, n + 1);
        for (i = 0; i < n; i++)
            names[i] = cmacs_handler_table[i].handler;
        g_once_init_leave(&once, 1);
    }

    return (const gchar *const *)names;
}

static const PodHandlerParamInfo *
pod_cmacs_module_get_handler_params(PodEventHandler *self,
                                    const gchar     *handler_name,
                                    guint           *n_params)
{
    const CmacsHandlerDesc *desc;

    (void)self;

    desc = pod_cmacs_handler_lookup(handler_name);
    if (desc == NULL || desc->n_params == 0)
    {
        *n_params = 0;
        return NULL;
    }

    *n_params = desc->n_params;
    return desc->params;
}

static const PodHandlerReturnInfo *
pod_cmacs_module_get_handler_return_fields(PodEventHandler *self,
                                           const gchar     *handler_name,
                                           guint           *n_fields)
{
    const CmacsHandlerDesc *desc;

    (void)self;

    desc = pod_cmacs_handler_lookup(handler_name);
    if (desc == NULL || desc->n_returns == 0)
    {
        *n_fields = 0;
        return NULL;
    }

    *n_fields = desc->n_returns;
    return desc->returns;
}

void
pod_cmacs_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event              = pod_cmacs_module_handle_event;
    iface->get_supported_handlers    = pod_cmacs_module_get_supported_handlers;
    iface->get_handler_params        = pod_cmacs_module_get_handler_params;
    iface->get_handler_return_fields = pod_cmacs_module_get_handler_return_fields;
}
