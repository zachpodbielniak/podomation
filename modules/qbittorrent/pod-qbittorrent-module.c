/* pod-qbittorrent-module.c — qBittorrent event source + handler module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Event source: polls /api/v2/sync/maindata using the RID-based delta
 * protocol.  Fires events on torrent state transitions and disk-space
 * thresholds.  Handler: wraps the qBittorrent Web API for torrent
 * management.
 */

#include <podomation.h>
#include <core/pod-http.h>

#include <json-glib/json-glib.h>
#include <libsoup/soup.h>
#include <string.h>
#include <time.h>

#include "pod-qbittorrent-module.h"

/* ------------------------------------------------------------------ */
/* Constants                                                           */
/* ------------------------------------------------------------------ */

#define DEFAULT_URL                    "http://localhost:8080"
#define DEFAULT_USERNAME               "admin"
#define DEFAULT_POLL_INTERVAL_MS       5000
#define DEFAULT_STALL_THRESHOLD_S      300
#define DEFAULT_FREE_SPACE_THRESHOLD_G 5

/* qBittorrent "seeding" states — state transitions to these fire
 * on_torrent_completed.                                              */
static const gchar *SEEDING_STATES[] = {
    "uploading", "stalledUP", "checkingUP", "queuedUP", "seeding",
    "forcedUP", NULL
};

/* ------------------------------------------------------------------ */
/* Instance structure                                                  */
/* ------------------------------------------------------------------ */

struct _PodQbittorrentModule
{
    PodModule    parent_instance;

    /* Config (copied from PodConfig on configure()) */
    gchar       *url;
    gchar       *username;
    gchar       *password;
    guint        poll_interval_ms;
    guint        stall_threshold_seconds;
    guint64      free_space_threshold_bytes; /* derived from _gb */

    /* libsoup session (owns cookie jar for session auth) */
    SoupSession *session;
    gboolean     logged_in;

    /* Polling timer */
    GSource     *timer_source;

    /* Sync API state */
    gint         last_rid;

    /* Torrent state tracking for event detection:
     *   known_states : hash_str -> state_str (gchar*)
     *   stall_times  : hash_str -> unix timestamp (gint64*)  */
    GHashTable  *known_states;
    GHashTable  *stall_times;

    /* Free-space low-event dedup: only fire on transition */
    gboolean     free_space_low_fired;
};

/* ------------------------------------------------------------------ */
/* Supported events / handlers (NULL-terminated)                       */
/* ------------------------------------------------------------------ */

static const gchar *qbt_source_events[] = {
    "on_torrent_completed",
    "on_torrent_added",
    "on_torrent_removed",
    "on_torrent_error",
    "on_torrent_stalled",
    "on_free_space_low",
    NULL
};

static const gchar *qbt_handler_names[] = {
    "add",
    "delete",
    "pause",
    "resume",
    "recheck",
    "reannounce",
    "set_category",
    "set_tags",
    "set_location",
    "set_limit",
    "set_speed_limit",
    "toggle_alt_speed",
    "get_info",
    "get_files",
    NULL
};

/* ------------------------------------------------------------------ */
/* Forward declarations                                                */
/* ------------------------------------------------------------------ */

static void pod_qbittorrent_module_event_source_init  (PodEventSourceInterface  *iface);
static void pod_qbittorrent_module_event_handler_init (PodEventHandlerInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (PodQbittorrentModule,
                                pod_qbittorrent_module,
                                POD_TYPE_MODULE,
    G_IMPLEMENT_INTERFACE (POD_TYPE_EVENT_SOURCE,
                           pod_qbittorrent_module_event_source_init)
    G_IMPLEMENT_INTERFACE (POD_TYPE_EVENT_HANDLER,
                           pod_qbittorrent_module_event_handler_init))

/* ------------------------------------------------------------------ */
/* Helpers: HTTP                                                       */
/* ------------------------------------------------------------------ */

/*
 * qbt_url:
 *
 * Builds a full API URL from the base URL and a path suffix.
 * Caller must g_free() the result.
 */
static gchar *
qbt_url (PodQbittorrentModule *self,
         const gchar          *path)
{
    return g_strconcat (self->url, path, NULL);
}

/*
 * qbt_send:
 *
 * Sends @msg via the shared session, reads the response body into
 * *@out_body (caller must g_free()), and returns the HTTP status code.
 * Returns 0 on network error.
 */
static guint
qbt_send (PodQbittorrentModule  *self,
          SoupMessage           *msg,
          gchar                **out_body)
{
    GBytes  *bytes;
    GError  *error = NULL;
    guint    status;

    bytes = pod_http_send_and_read (self->session, msg, NULL, &error);
    if (bytes == NULL)
    {
        g_warning ("QbittorrentModule: HTTP error: %s",
                   error ? error->message : "unknown");
        g_clear_error (&error);
        return 0;
    }

    status = soup_message_get_status (msg);

    if (out_body != NULL)
    {
        gsize        len;
        const guint8 *data = g_bytes_get_data (bytes, &len);
        *out_body = g_strndup ((const gchar *) data, len);
    }

    g_bytes_unref (bytes);
    return status;
}

/*
 * qbt_post_form:
 *
 * Helper: POST a form-encoded body to @path.  Returns HTTP status.
 */
static guint
qbt_post_form (PodQbittorrentModule  *self,
               const gchar           *path,
               const gchar           *form_body,
               gchar                **out_body)
{
    SoupMessage *msg;
    gchar       *url;
    GBytes      *body_bytes;
    guint        status;

    url  = qbt_url (self, path);
    msg  = pod_http_message_new ("POST", url, POD_HTTP_CARRIES_CREDENTIALS);
    g_free (url);

    if (msg == NULL)
        return 0;

    body_bytes = g_bytes_new (form_body, strlen (form_body));
    soup_message_set_request_body_from_bytes (msg,
                                              "application/x-www-form-urlencoded",
                                              body_bytes);
    g_bytes_unref (body_bytes);

    status = qbt_send (self, msg, out_body);
    g_object_unref (msg);
    return status;
}

/*
 * qbt_get:
 *
 * Helper: GET @path.  Returns HTTP status.
 */
static guint
qbt_get (PodQbittorrentModule  *self,
         const gchar           *path,
         gchar                **out_body)
{
    SoupMessage *msg;
    gchar       *url;
    guint        status;

    url = qbt_url (self, path);
    msg = pod_http_message_new ("GET", url, POD_HTTP_CARRIES_CREDENTIALS);
    g_free (url);

    if (msg == NULL)
        return 0;

    status = qbt_send (self, msg, out_body);
    g_object_unref (msg);
    return status;
}

/* ------------------------------------------------------------------ */
/* Helpers: Authentication                                             */
/* ------------------------------------------------------------------ */

static gboolean
qbt_login (PodQbittorrentModule *self)
{
    gchar *form;
    gchar *body  = NULL;
    guint  status;

    form   = soup_form_encode ("username", self->username ? self->username : "",
                               "password", self->password ? self->password : "",
                               NULL);
    status = qbt_post_form (self, "/api/v2/auth/login", form, &body);
    g_free (form);

    if (status == SOUP_STATUS_OK && body != NULL &&
        g_str_has_prefix (body, "Ok"))
    {
        self->logged_in = TRUE;
        g_free (body);
        return TRUE;
    }

    g_warning ("QbittorrentModule: login failed (status=%u body=%s)",
               status, body ? body : "(null)");
    g_free (body);
    self->logged_in = FALSE;
    return FALSE;
}

static gboolean
qbt_ensure_logged_in (PodQbittorrentModule *self)
{
    if (!self->logged_in)
        return qbt_login (self);
    return TRUE;
}

/* ------------------------------------------------------------------ */
/* Helpers: JSON                                                       */
/* ------------------------------------------------------------------ */

/*
 * json_object_get_string_safe:
 * Returns a g_strdup copy of the string member, or NULL.
 */
static gchar *
json_get_str (JsonObject  *obj,
              const gchar *key)
{
    JsonNode *node = json_object_get_member (obj, key);
    if (node == NULL || JSON_NODE_TYPE (node) != JSON_NODE_VALUE)
        return NULL;
    return g_strdup (json_node_get_string (node));
}

/*
 * json_get_int:
 * Returns integer member, or default_val if absent.
 */
static gint64
json_get_int (JsonObject  *obj,
              const gchar *key,
              gint64       default_val)
{
    JsonNode *node = json_object_get_member (obj, key);
    if (node == NULL || JSON_NODE_TYPE (node) != JSON_NODE_VALUE)
        return default_val;
    return json_node_get_int (node);
}

/*
 * json_get_double:
 * Returns double member, or default_val if absent.
 */
static gdouble
json_get_double (JsonObject  *obj,
                 const gchar *key,
                 gdouble      default_val)
{
    JsonNode *node = json_object_get_member (obj, key);
    if (node == NULL || JSON_NODE_TYPE (node) != JSON_NODE_VALUE)
        return default_val;
    return json_node_get_double (node);
}

/* ------------------------------------------------------------------ */
/* Helpers: GVariant event data construction                           */
/* ------------------------------------------------------------------ */

/*
 * build_torrent_variant:
 *
 * Constructs an a{sv} GVariant from a torrent JsonObject.
 */
static GVariant *
build_torrent_variant (const gchar *hash,
                       JsonObject  *torrent)
{
    GVariantBuilder b;
    gchar           *name, *state, *save_path, *category, *tags;
    gint64           size, dlspeed, upspeed, eta, seeds, leechs;
    gdouble          progress, ratio;

    name      = json_get_str (torrent, "name");
    state     = json_get_str (torrent, "state");
    save_path = json_get_str (torrent, "save_path");
    category  = json_get_str (torrent, "category");
    tags      = json_get_str (torrent, "tags");
    size      = json_get_int (torrent, "size",        0);
    dlspeed   = json_get_int (torrent, "dlspeed",     0);
    upspeed   = json_get_int (torrent, "upspeed",     0);
    eta       = json_get_int (torrent, "eta",         0);
    seeds     = json_get_int (torrent, "num_seeds",   0);
    leechs    = json_get_int (torrent, "num_leechs",  0);
    progress  = json_get_double (torrent, "progress", 0.0);
    ratio     = json_get_double (torrent, "ratio",    0.0);

    g_variant_builder_init (&b, G_VARIANT_TYPE ("a{sv}"));

    g_variant_builder_add (&b, "{sv}", "hash",
                           g_variant_new_string (hash ? hash : ""));
    g_variant_builder_add (&b, "{sv}", "name",
                           g_variant_new_string (name ? name : ""));
    g_variant_builder_add (&b, "{sv}", "state",
                           g_variant_new_string (state ? state : ""));
    g_variant_builder_add (&b, "{sv}", "save_path",
                           g_variant_new_string (save_path ? save_path : ""));
    g_variant_builder_add (&b, "{sv}", "category",
                           g_variant_new_string (category ? category : ""));
    g_variant_builder_add (&b, "{sv}", "tags",
                           g_variant_new_string (tags ? tags : ""));
    g_variant_builder_add (&b, "{sv}", "size",
                           g_variant_new_int64 (size));
    g_variant_builder_add (&b, "{sv}", "dlspeed",
                           g_variant_new_int64 (dlspeed));
    g_variant_builder_add (&b, "{sv}", "upspeed",
                           g_variant_new_int64 (upspeed));
    g_variant_builder_add (&b, "{sv}", "eta",
                           g_variant_new_int64 (eta));
    g_variant_builder_add (&b, "{sv}", "num_seeds",
                           g_variant_new_int64 (seeds));
    g_variant_builder_add (&b, "{sv}", "num_leechs",
                           g_variant_new_int64 (leechs));
    g_variant_builder_add (&b, "{sv}", "progress",
                           g_variant_new_double (progress));
    g_variant_builder_add (&b, "{sv}", "ratio",
                           g_variant_new_double (ratio));

    g_free (name);
    g_free (state);
    g_free (save_path);
    g_free (category);
    g_free (tags);

    return g_variant_builder_end (&b);
}

/* ------------------------------------------------------------------ */
/* Helpers: state predicates                                           */
/* ------------------------------------------------------------------ */

static gboolean
state_is_seeding (const gchar *state)
{
    guint i;
    if (state == NULL)
        return FALSE;
    for (i = 0; SEEDING_STATES[i] != NULL; i++)
        if (g_strcmp0 (state, SEEDING_STATES[i]) == 0)
            return TRUE;
    return FALSE;
}

static gboolean
state_is_stalled (const gchar *state)
{
    return g_strcmp0 (state, "stalledDL") == 0 ||
           g_strcmp0 (state, "stalledUP") == 0;
}

static gboolean
state_is_error (const gchar *state)
{
    return g_strcmp0 (state, "error") == 0 ||
           g_strcmp0 (state, "missingFiles") == 0;
}

/* ------------------------------------------------------------------ */
/* Core: delta processing                                              */
/* ------------------------------------------------------------------ */

static void
process_torrent_delta (PodQbittorrentModule *self,
                       const gchar          *hash,
                       JsonObject           *torrent)
{
    gchar       *new_state;
    const gchar *old_state;
    GVariant    *event_data;
    gint64       now;

    new_state = json_get_str (torrent, "state");
    if (new_state == NULL)
    {
        /* Partial update with no state change — nothing to evaluate */
        return;
    }

    old_state = g_hash_table_lookup (self->known_states, hash);

    /* ---- on_torrent_added: first time we see this hash ----------- */
    if (old_state == NULL)
    {
        event_data = g_variant_ref_sink (build_torrent_variant (hash, torrent));
        g_signal_emit_by_name (self, "event-fired", "on_torrent_added",
                               event_data);
        g_variant_unref (event_data);
    }

    /* ---- on_torrent_completed: transition into a seeding state --- */
    if (!state_is_seeding (old_state) && state_is_seeding (new_state))
    {
        event_data = g_variant_ref_sink (build_torrent_variant (hash, torrent));
        g_signal_emit_by_name (self, "event-fired", "on_torrent_completed",
                               event_data);
        g_variant_unref (event_data);
        /* Clear any stall timer on completion */
        g_hash_table_remove (self->stall_times, hash);
    }

    /* ---- on_torrent_error: entered error / missing-files state --- */
    if (!state_is_error (old_state) && state_is_error (new_state))
    {
        event_data = g_variant_ref_sink (build_torrent_variant (hash, torrent));
        g_signal_emit_by_name (self, "event-fired", "on_torrent_error",
                               event_data);
        g_variant_unref (event_data);
    }

    /* ---- on_torrent_stalled: stuck in stalled for threshold ------- */
    now = (gint64) time (NULL);

    if (state_is_stalled (new_state))
    {
        if (!g_hash_table_contains (self->stall_times, hash))
        {
            gint64 *ts = g_new (gint64, 1);
            *ts = now;
            g_hash_table_insert (self->stall_times, g_strdup (hash), ts);
        }
        else
        {
            gint64 *stall_start = g_hash_table_lookup (self->stall_times, hash);
            if (stall_start != NULL &&
                (now - *stall_start) >= (gint64) self->stall_threshold_seconds)
            {
                event_data = g_variant_ref_sink (
                    build_torrent_variant (hash, torrent));
                g_signal_emit_by_name (self, "event-fired",
                                       "on_torrent_stalled", event_data);
                g_variant_unref (event_data);
                /* Remove so we don't keep firing every poll */
                g_hash_table_remove (self->stall_times, hash);
            }
        }
    }
    else
    {
        /* No longer stalled — clear the timer */
        g_hash_table_remove (self->stall_times, hash);
    }

    /* Update known state */
    g_hash_table_insert (self->known_states,
                         g_strdup (hash),
                         g_strdup (new_state));
    g_free (new_state);
}

static void
process_server_state (PodQbittorrentModule *self,
                      JsonObject           *server_state)
{
    gint64       free_bytes;
    guint64      threshold;
    GVariantBuilder b;
    GVariant    *event_data;

    if (self->free_space_threshold_bytes == 0)
        return;

    free_bytes = json_get_int (server_state, "free_space_on_disk", -1);
    if (free_bytes < 0)
        return;

    threshold = self->free_space_threshold_bytes;

    if ((guint64) free_bytes < threshold && !self->free_space_low_fired)
    {
        g_variant_builder_init (&b, G_VARIANT_TYPE ("a{sv}"));
        g_variant_builder_add (&b, "{sv}", "free_space_bytes",
                               g_variant_new_int64 (free_bytes));
        g_variant_builder_add (&b, "{sv}", "threshold_bytes",
                               g_variant_new_uint64 (threshold));
        event_data = g_variant_ref_sink (g_variant_builder_end (&b));
        g_signal_emit_by_name (self, "event-fired", "on_free_space_low",
                               event_data);
        g_variant_unref (event_data);
        self->free_space_low_fired = TRUE;
    }
    else if ((guint64) free_bytes >= threshold)
    {
        /* Recovered — allow re-firing next time space drops */
        self->free_space_low_fired = FALSE;
    }
}

/*
 * qbt_poll:
 *
 * Timer callback: fetches the delta-sync maindata, processes torrent
 * state changes, and fires events.  Returns G_SOURCE_CONTINUE.
 */
static gboolean
qbt_poll (gpointer user_data)
{
    PodQbittorrentModule *self = POD_QBITTORRENT_MODULE (user_data);
    gchar                *path;
    gchar                *body  = NULL;
    guint                 status;
    JsonParser           *parser;
    GError               *error = NULL;

    if (!qbt_ensure_logged_in (self))
        return G_SOURCE_CONTINUE;

    path = g_strdup_printf ("/api/v2/sync/maindata?rid=%d", self->last_rid);
    status = qbt_get (self, path, &body);
    g_free (path);

    if (status == SOUP_STATUS_FORBIDDEN || status == SOUP_STATUS_UNAUTHORIZED)
    {
        /* Session expired — force re-login on next poll */
        self->logged_in = FALSE;
        g_free (body);
        return G_SOURCE_CONTINUE;
    }

    if (status != SOUP_STATUS_OK || body == NULL)
    {
        g_free (body);
        return G_SOURCE_CONTINUE;
    }

    parser = json_parser_new ();
    if (!json_parser_load_from_data (parser, body, -1, &error))
    {
        g_warning ("QbittorrentModule: failed to parse maindata JSON: %s",
                   error->message);
        g_clear_error (&error);
        g_object_unref (parser);
        g_free (body);
        return G_SOURCE_CONTINUE;
    }

    g_free (body);

    {
        JsonNode   *root;
        JsonObject *root_obj;
        JsonObject *torrents_obj;
        JsonObject *server_state_obj;
        JsonArray  *removed_arr;
        JsonNode   *node;
        gint64      new_rid;

        root = json_parser_get_root (parser);
        if (root == NULL || JSON_NODE_TYPE (root) != JSON_NODE_OBJECT)
            goto done;

        root_obj = json_node_get_object (root);

        /* Update RID for next poll */
        new_rid = json_get_int (root_obj, "rid", (gint64) self->last_rid);
        self->last_rid = (gint) new_rid;

        /* Process changed torrents */
        node = json_object_get_member (root_obj, "torrents");
        if (node != NULL && JSON_NODE_TYPE (node) == JSON_NODE_OBJECT)
        {
            GList      *members;
            GList      *l;

            torrents_obj = json_node_get_object (node);
            members = json_object_get_members (torrents_obj);

            for (l = members; l != NULL; l = l->next)
            {
                const gchar *hash    = (const gchar *) l->data;
                JsonNode    *tnode   = json_object_get_member (torrents_obj,
                                                               hash);
                if (tnode != NULL &&
                    JSON_NODE_TYPE (tnode) == JSON_NODE_OBJECT)
                {
                    process_torrent_delta (self, hash,
                                           json_node_get_object (tnode));
                }
            }

            g_list_free (members);
        }

        /* Process removed torrents */
        node = json_object_get_member (root_obj, "torrents_removed");
        if (node != NULL && JSON_NODE_TYPE (node) == JSON_NODE_ARRAY)
        {
            GVariantBuilder b;
            guint           i;

            removed_arr = json_node_get_array (node);

            for (i = 0; i < json_array_get_length (removed_arr); i++)
            {
                const gchar *hash;
                GVariant    *event_data;

                hash = json_array_get_string_element (removed_arr, i);
                if (hash == NULL)
                    continue;

                g_variant_builder_init (&b, G_VARIANT_TYPE ("a{sv}"));
                g_variant_builder_add (&b, "{sv}", "hash",
                                       g_variant_new_string (hash));
                event_data = g_variant_ref_sink (g_variant_builder_end (&b));
                g_signal_emit_by_name (self, "event-fired",
                                       "on_torrent_removed", event_data);
                g_variant_unref (event_data);

                g_hash_table_remove (self->known_states, hash);
                g_hash_table_remove (self->stall_times, hash);
            }
        }

        /* Process server state (free space etc.) */
        node = json_object_get_member (root_obj, "server_state");
        if (node != NULL && JSON_NODE_TYPE (node) == JSON_NODE_OBJECT)
        {
            server_state_obj = json_node_get_object (node);
            process_server_state (self, server_state_obj);
        }
    }

done:
    g_object_unref (parser);
    return G_SOURCE_CONTINUE;
}

/* ------------------------------------------------------------------ */
/* PodEventSource interface                                            */
/* ------------------------------------------------------------------ */

static gboolean
pod_qbittorrent_module_start (PodEventSource  *source,
                              GMainContext    *context,
                              GError         **error)
{
    PodQbittorrentModule *self = POD_QBITTORRENT_MODULE (source);

    (void) error;

    if (self->timer_source != NULL)
        return TRUE; /* already running */

    if (self->session == NULL)
    {
        SoupCookieJar *jar;
        self->session = soup_session_new_with_options (
            "user-agent", "podomation-qbittorrent/1.0",
            NULL);
        jar = soup_cookie_jar_new ();
        soup_session_add_feature (self->session,
                                  SOUP_SESSION_FEATURE (jar));
        g_object_unref (jar);
    }

    /* Immediate first poll */
    qbt_poll (self);

    /*
     * The GSource is held, not its id. g_source_attach() returns an id
     * scoped to the context it attached to, and g_source_remove()
     * searches the default one -- so under an embedded engine the stop
     * path found nothing, the timer kept polling into a stopped module,
     * and whatever held the same small integer in the default context
     * was destroyed instead.
     */
    self->timer_source = pod_timeout_source_attach (
        context,
        self->poll_interval_ms > 0 ? self->poll_interval_ms
                                   : DEFAULT_POLL_INTERVAL_MS,
        qbt_poll, self);

    return TRUE;
}

static void
pod_qbittorrent_module_stop (PodEventSource *source)
{
    PodQbittorrentModule *self = POD_QBITTORRENT_MODULE (source);

    pod_source_clear (&self->timer_source);
}

static PodEventKind
pod_qbittorrent_module_get_event_kind (PodEventSource *source)
{
    (void) source;
    return POD_EVENT_KIND_CUSTOM;
}

static const gchar *const *
pod_qbittorrent_module_get_supported_events (PodEventSource *source)
{
    (void) source;
    return qbt_source_events;
}

static void
pod_qbittorrent_module_event_source_init (PodEventSourceInterface *iface)
{
    iface->start                = pod_qbittorrent_module_start;
    iface->stop                 = pod_qbittorrent_module_stop;
    iface->get_event_kind       = pod_qbittorrent_module_get_event_kind;
    iface->get_supported_events = pod_qbittorrent_module_get_supported_events;
}

/* ------------------------------------------------------------------ */
/* Handler helpers: API calls                                          */
/* ------------------------------------------------------------------ */

/*
 * qbt_post_hashes:
 *
 * Posts a hashes= form field to a torrent action endpoint.
 */
static gboolean
qbt_post_hashes (PodQbittorrentModule *self,
                 const gchar          *path,
                 const gchar          *hash)
{
    gchar *form;
    guint  status;

    form   = soup_form_encode ("hashes", hash, NULL);
    status = qbt_post_form (self, path, form, NULL);
    g_free (form);
    return SOUP_STATUS_IS_SUCCESSFUL (status);
}

static gboolean
handler_add (PodQbittorrentModule *self,
             const gchar          *url_str,
             GVariant            **result)
{
    gchar *form;
    guint  status;

    form   = soup_form_encode ("urls", url_str, NULL);
    status = qbt_post_form (self, "/api/v2/torrents/add", form, NULL);
    g_free (form);

    if (result != NULL)
    {
        GVariantBuilder b;
        g_variant_builder_init (&b, G_VARIANT_TYPE ("a{sv}"));
        g_variant_builder_add (&b, "{sv}", "success",
                               g_variant_new_boolean (
                                   SOUP_STATUS_IS_SUCCESSFUL (status)));
        *result = g_variant_builder_end (&b);
    }
    return SOUP_STATUS_IS_SUCCESSFUL (status);
}

static gboolean
handler_delete (PodQbittorrentModule *self,
                const gchar          *hash,
                gboolean              delete_files,
                GVariant            **result)
{
    gchar *form;
    guint  status;

    form   = soup_form_encode ("hashes", hash,
                               "deleteFiles", delete_files ? "true" : "false",
                               NULL);
    status = qbt_post_form (self, "/api/v2/torrents/delete", form, NULL);
    g_free (form);

    if (result != NULL)
    {
        GVariantBuilder b;
        g_variant_builder_init (&b, G_VARIANT_TYPE ("a{sv}"));
        g_variant_builder_add (&b, "{sv}", "success",
                               g_variant_new_boolean (
                                   SOUP_STATUS_IS_SUCCESSFUL (status)));
        *result = g_variant_builder_end (&b);
    }
    return SOUP_STATUS_IS_SUCCESSFUL (status);
}

static gboolean
handler_set_category (PodQbittorrentModule *self,
                      const gchar          *hash,
                      const gchar          *category,
                      GVariant            **result)
{
    gchar *form;
    guint  status;

    form   = soup_form_encode ("hashes", hash, "category", category, NULL);
    status = qbt_post_form (self, "/api/v2/torrents/setCategory", form, NULL);
    g_free (form);

    if (result != NULL)
    {
        GVariantBuilder b;
        g_variant_builder_init (&b, G_VARIANT_TYPE ("a{sv}"));
        g_variant_builder_add (&b, "{sv}", "success",
                               g_variant_new_boolean (
                                   SOUP_STATUS_IS_SUCCESSFUL (status)));
        *result = g_variant_builder_end (&b);
    }
    return SOUP_STATUS_IS_SUCCESSFUL (status);
}

static gboolean
handler_set_tags (PodQbittorrentModule *self,
                  const gchar          *hash,
                  const gchar          *tags,
                  GVariant            **result)
{
    gchar *form;
    guint  status;

    /* qBittorrent expects tags as comma-separated in the "tags" field */
    form   = soup_form_encode ("hashes", hash, "tags", tags, NULL);
    status = qbt_post_form (self, "/api/v2/torrents/addTags", form, NULL);
    g_free (form);

    if (result != NULL)
    {
        GVariantBuilder b;
        g_variant_builder_init (&b, G_VARIANT_TYPE ("a{sv}"));
        g_variant_builder_add (&b, "{sv}", "success",
                               g_variant_new_boolean (
                                   SOUP_STATUS_IS_SUCCESSFUL (status)));
        *result = g_variant_builder_end (&b);
    }
    return SOUP_STATUS_IS_SUCCESSFUL (status);
}

static gboolean
handler_set_location (PodQbittorrentModule *self,
                      const gchar          *hash,
                      const gchar          *path,
                      GVariant            **result)
{
    gchar *form;
    guint  status;

    form   = soup_form_encode ("hashes", hash, "location", path, NULL);
    status = qbt_post_form (self, "/api/v2/torrents/setLocation", form, NULL);
    g_free (form);

    if (result != NULL)
    {
        GVariantBuilder b;
        g_variant_builder_init (&b, G_VARIANT_TYPE ("a{sv}"));
        g_variant_builder_add (&b, "{sv}", "success",
                               g_variant_new_boolean (
                                   SOUP_STATUS_IS_SUCCESSFUL (status)));
        *result = g_variant_builder_end (&b);
    }
    return SOUP_STATUS_IS_SUCCESSFUL (status);
}

static gboolean
handler_set_limit (PodQbittorrentModule *self,
                   const gchar          *hash,
                   const gchar          *ratio_limit,
                   const gchar          *seeding_time_limit,
                   GVariant            **result)
{
    gchar *form;
    guint  status;

    form   = soup_form_encode ("hashes",           hash,
                               "ratioLimit",       ratio_limit,
                               "seedingTimeLimit", seeding_time_limit,
                               NULL);
    status = qbt_post_form (self, "/api/v2/torrents/setShareLimits", form,
                            NULL);
    g_free (form);

    if (result != NULL)
    {
        GVariantBuilder b;
        g_variant_builder_init (&b, G_VARIANT_TYPE ("a{sv}"));
        g_variant_builder_add (&b, "{sv}", "success",
                               g_variant_new_boolean (
                                   SOUP_STATUS_IS_SUCCESSFUL (status)));
        *result = g_variant_builder_end (&b);
    }
    return SOUP_STATUS_IS_SUCCESSFUL (status);
}

static gboolean
handler_set_speed_limit (PodQbittorrentModule *self,
                         gint64                dl_limit,
                         gint64                ul_limit,
                         GVariant            **result)
{
    gchar *dl_str, *ul_str, *form;
    guint  status_dl, status_ul;

    dl_str    = g_strdup_printf ("%" G_GINT64_FORMAT, dl_limit);
    ul_str    = g_strdup_printf ("%" G_GINT64_FORMAT, ul_limit);
    form      = soup_form_encode ("limit", dl_str, NULL);
    status_dl = qbt_post_form (self, "/api/v2/transfer/setDownloadLimit",
                               form, NULL);
    g_free (form);

    form      = soup_form_encode ("limit", ul_str, NULL);
    status_ul = qbt_post_form (self, "/api/v2/transfer/setUploadLimit",
                               form, NULL);
    g_free (form);
    g_free (dl_str);
    g_free (ul_str);

    if (result != NULL)
    {
        GVariantBuilder b;
        g_variant_builder_init (&b, G_VARIANT_TYPE ("a{sv}"));
        g_variant_builder_add (&b, "{sv}", "success",
                               g_variant_new_boolean (
                                   SOUP_STATUS_IS_SUCCESSFUL (status_dl) &&
                                   SOUP_STATUS_IS_SUCCESSFUL (status_ul)));
        *result = g_variant_builder_end (&b);
    }
    return SOUP_STATUS_IS_SUCCESSFUL (status_dl) &&
           SOUP_STATUS_IS_SUCCESSFUL (status_ul);
}

/*
 * handler_get_info:
 *
 * Fetches full torrent properties for @hash.  Builds a result a{sv}
 * containing save_path, name, state, size, ratio, category, tags, and
 * all other standard fields.  This is the key handler for pipelining
 * file-location data into subsequent bindings.
 */
static gboolean
handler_get_info (PodQbittorrentModule *self,
                  const gchar          *hash,
                  GVariant            **result)
{
    gchar      *path;
    gchar      *body     = NULL;
    guint       status;
    JsonParser *parser;
    GError     *error    = NULL;
    gboolean    ok       = FALSE;

    path   = g_strdup_printf ("/api/v2/torrents/info?hashes=%s", hash);
    status = qbt_get (self, path, &body);
    g_free (path);

    if (!SOUP_STATUS_IS_SUCCESSFUL (status) || body == NULL)
    {
        g_free (body);
        if (result != NULL) *result = NULL;
        return FALSE;
    }

    parser = json_parser_new ();
    if (!json_parser_load_from_data (parser, body, -1, &error))
    {
        g_clear_error (&error);
        g_object_unref (parser);
        g_free (body);
        if (result != NULL) *result = NULL;
        return FALSE;
    }
    g_free (body);

    {
        JsonNode  *root = json_parser_get_root (parser);
        JsonArray *arr;
        JsonNode  *item_node;
        JsonObject *item;

        if (root == NULL || JSON_NODE_TYPE (root) != JSON_NODE_ARRAY)
            goto info_done;

        arr = json_node_get_array (root);
        if (json_array_get_length (arr) == 0)
            goto info_done;

        item_node = json_array_get_element (arr, 0);
        if (JSON_NODE_TYPE (item_node) != JSON_NODE_OBJECT)
            goto info_done;

        item = json_node_get_object (item_node);

        if (result != NULL)
            *result = g_variant_ref_sink (build_torrent_variant (hash, item));

        ok = TRUE;
    }

info_done:
    g_object_unref (parser);
    if (!ok && result != NULL) *result = NULL;
    return ok;
}

/*
 * handler_get_files:
 *
 * Returns the file list for a torrent as an a{sv} containing:
 *   files: av — array of a{sv} with name (string), size (int64),
 *          progress (double), save_path (string — base save_path),
 *          full_path (string — save_path + "/" + name).
 */
static gboolean
handler_get_files (PodQbittorrentModule *self,
                   const gchar          *hash,
                   GVariant            **result)
{
    gchar      *path;
    gchar      *body     = NULL;
    gchar      *save_path = NULL;
    guint       status;
    JsonParser *parser;
    GError     *error    = NULL;
    gboolean    ok       = FALSE;

    /* First get the save_path via get_info */
    {
        gchar *info_path = g_strdup_printf (
            "/api/v2/torrents/info?hashes=%s", hash);
        gchar *info_body = NULL;
        if (qbt_get (self, info_path, &info_body) == SOUP_STATUS_OK &&
            info_body != NULL)
        {
            JsonParser *ip = json_parser_new ();
            if (json_parser_load_from_data (ip, info_body, -1, NULL))
            {
                JsonNode *r = json_parser_get_root (ip);
                if (r && JSON_NODE_TYPE (r) == JSON_NODE_ARRAY)
                {
                    JsonArray *a = json_node_get_array (r);
                    if (json_array_get_length (a) > 0)
                    {
                        JsonObject *obj = json_node_get_object (
                            json_array_get_element (a, 0));
                        save_path = json_get_str (obj, "save_path");
                    }
                }
            }
            g_object_unref (ip);
        }
        g_free (info_path);
        g_free (info_body);
    }

    path   = g_strdup_printf ("/api/v2/torrents/files?hash=%s", hash);
    status = qbt_get (self, path, &body);
    g_free (path);

    if (!SOUP_STATUS_IS_SUCCESSFUL (status) || body == NULL)
    {
        g_free (body);
        g_free (save_path);
        if (result != NULL) *result = NULL;
        return FALSE;
    }

    parser = json_parser_new ();
    if (!json_parser_load_from_data (parser, body, -1, &error))
    {
        g_clear_error (&error);
        g_object_unref (parser);
        g_free (body);
        g_free (save_path);
        if (result != NULL) *result = NULL;
        return FALSE;
    }
    g_free (body);

    {
        JsonNode        *root = json_parser_get_root (parser);
        JsonArray       *arr;
        GVariantBuilder  outer, files_builder;
        guint            i, len;

        if (root == NULL || JSON_NODE_TYPE (root) != JSON_NODE_ARRAY)
            goto files_done;

        arr = json_node_get_array (root);
        len = json_array_get_length (arr);

        g_variant_builder_init (&files_builder, G_VARIANT_TYPE ("av"));

        for (i = 0; i < len; i++)
        {
            JsonObject      *file_obj;
            GVariantBuilder  fb;
            gchar           *name;
            gchar           *full_path;
            gint64           size;
            gdouble          progress;

            JsonNode *fn = json_array_get_element (arr, i);
            if (JSON_NODE_TYPE (fn) != JSON_NODE_OBJECT)
                continue;

            file_obj  = json_node_get_object (fn);
            name      = json_get_str (file_obj, "name");
            size      = json_get_int (file_obj, "size", 0);
            progress  = json_get_double (file_obj, "progress", 0.0);
            full_path = (save_path && name)
                ? g_strdup_printf ("%s/%s", save_path, name)
                : g_strdup (name ? name : "");

            g_variant_builder_init (&fb, G_VARIANT_TYPE ("a{sv}"));
            g_variant_builder_add (&fb, "{sv}", "name",
                                   g_variant_new_string (name ? name : ""));
            g_variant_builder_add (&fb, "{sv}", "size",
                                   g_variant_new_int64 (size));
            g_variant_builder_add (&fb, "{sv}", "progress",
                                   g_variant_new_double (progress));
            g_variant_builder_add (&fb, "{sv}", "save_path",
                                   g_variant_new_string (
                                       save_path ? save_path : ""));
            g_variant_builder_add (&fb, "{sv}", "full_path",
                                   g_variant_new_string (full_path));

            g_variant_builder_add (&files_builder, "v",
                                   g_variant_builder_end (&fb));

            g_free (name);
            g_free (full_path);
        }

        g_variant_builder_init (&outer, G_VARIANT_TYPE ("a{sv}"));
        g_variant_builder_add (&outer, "{sv}", "hash",
                               g_variant_new_string (hash));
        g_variant_builder_add (&outer, "{sv}", "save_path",
                               g_variant_new_string (
                                   save_path ? save_path : ""));
        g_variant_builder_add (&outer, "{sv}", "files",
                               g_variant_new ("v",
                                              g_variant_builder_end (
                                                  &files_builder)));

        if (result != NULL)
            *result = g_variant_ref_sink (g_variant_builder_end (&outer));

        ok = TRUE;
    }

files_done:
    g_object_unref (parser);
    g_free (save_path);
    if (!ok && result != NULL) *result = NULL;
    return ok;
}

/* ------------------------------------------------------------------ */
/* PodEventHandler interface                                           */
/* ------------------------------------------------------------------ */

/*
 * param_string:
 * Extract a string from params tuple at index @idx.
 * Returns NULL if absent or wrong type.
 */
static const gchar *
param_string (GVariant *params, gsize idx)
{
    GVariant    *child;
    const gchar *val;

    if (params == NULL ||
        !g_variant_is_of_type (params, G_VARIANT_TYPE_TUPLE))
        return NULL;

    if (idx >= g_variant_n_children (params))
        return NULL;

    child = g_variant_get_child_value (params, idx);
    if (g_variant_is_of_type (child, G_VARIANT_TYPE_STRING))
        val = g_variant_get_string (child, NULL);
    else
        val = NULL;
    g_variant_unref (child);
    return val;
}

/*
 * param_bool:
 * Extract a boolean from params tuple at @idx (default FALSE).
 */
static gboolean
param_bool (GVariant *params, gsize idx)
{
    GVariant *child;
    gboolean  val = FALSE;

    if (params == NULL ||
        !g_variant_is_of_type (params, G_VARIANT_TYPE_TUPLE))
        return FALSE;

    if (idx >= g_variant_n_children (params))
        return FALSE;

    child = g_variant_get_child_value (params, idx);
    if (g_variant_is_of_type (child, G_VARIANT_TYPE_BOOLEAN))
        val = g_variant_get_boolean (child);
    g_variant_unref (child);
    return val;
}

/*
 * param_int64:
 * Extract an int64 from params tuple at @idx (default 0).
 */
static gint64
param_int64 (GVariant *params, gsize idx)
{
    GVariant *child;
    gint64    val = 0;

    if (params == NULL ||
        !g_variant_is_of_type (params, G_VARIANT_TYPE_TUPLE))
        return 0;

    if (idx >= g_variant_n_children (params))
        return 0;

    child = g_variant_get_child_value (params, idx);
    if (g_variant_is_of_type (child, G_VARIANT_TYPE_INT64))
        val = g_variant_get_int64 (child);
    else if (g_variant_is_of_type (child, G_VARIANT_TYPE_INT32))
        val = (gint64) g_variant_get_int32 (child);
    g_variant_unref (child);
    return val;
}

static gboolean
pod_qbittorrent_module_handle_event (PodEventHandler  *handler,
                                     const gchar      *event_name,
                                     GVariant         *event_data,
                                     GVariant         *params,
                                     GVariant        **result)
{
    PodQbittorrentModule *self = POD_QBITTORRENT_MODULE (handler);

    (void) event_data;

    g_return_val_if_fail (event_name != NULL, FALSE);

    /* Check for unknown handler before any network operations. */
    {
        const gchar *const *p;
        gboolean found = FALSE;
        for (p = qbt_handler_names; *p != NULL; p++)
        {
            if (g_strcmp0 (event_name, *p) == 0)
            {
                found = TRUE;
                break;
            }
        }
        if (!found)
        {
            g_warning ("QbittorrentModule: unsupported handler '%s'",
                       event_name);
            if (result != NULL) *result = NULL;
            return FALSE;
        }
    }

    if (!qbt_ensure_logged_in (self))
    {
        if (result != NULL) *result = NULL;
        return FALSE;
    }

    /* ---- add(url) --------------------------------------------- */
    if (g_strcmp0 (event_name, "add") == 0)
    {
        const gchar *url_str = param_string (params, 0);
        if (url_str == NULL)
        {
            g_warning ("QbittorrentModule: add() requires url argument");
            if (result != NULL) *result = NULL;
            return FALSE;
        }
        return handler_add (self, url_str, result);
    }

    /* ---- delete(hash, [delete_files=false]) -------------------- */
    if (g_strcmp0 (event_name, "delete") == 0)
    {
        const gchar *hash         = param_string (params, 0);
        gboolean     delete_files = param_bool (params, 1);
        if (hash == NULL)
        {
            g_warning ("QbittorrentModule: delete() requires hash argument");
            if (result != NULL) *result = NULL;
            return FALSE;
        }
        return handler_delete (self, hash, delete_files, result);
    }

    /* ---- pause(hash) ------------------------------------------ */
    if (g_strcmp0 (event_name, "pause") == 0)
    {
        const gchar *hash = param_string (params, 0);
        gboolean     ok;
        if (hash == NULL)
        {
            if (result != NULL) *result = NULL;
            return FALSE;
        }
        ok = qbt_post_hashes (self, "/api/v2/torrents/pause", hash);
        if (result != NULL)
        {
            GVariantBuilder b;
            g_variant_builder_init (&b, G_VARIANT_TYPE ("a{sv}"));
            g_variant_builder_add (&b, "{sv}", "success",
                                   g_variant_new_boolean (ok));
            *result = g_variant_builder_end (&b);
        }
        return ok;
    }

    /* ---- resume(hash) ----------------------------------------- */
    if (g_strcmp0 (event_name, "resume") == 0)
    {
        const gchar *hash = param_string (params, 0);
        gboolean     ok;
        if (hash == NULL)
        {
            if (result != NULL) *result = NULL;
            return FALSE;
        }
        ok = qbt_post_hashes (self, "/api/v2/torrents/resume", hash);
        if (result != NULL)
        {
            GVariantBuilder b;
            g_variant_builder_init (&b, G_VARIANT_TYPE ("a{sv}"));
            g_variant_builder_add (&b, "{sv}", "success",
                                   g_variant_new_boolean (ok));
            *result = g_variant_builder_end (&b);
        }
        return ok;
    }

    /* ---- recheck(hash) ---------------------------------------- */
    if (g_strcmp0 (event_name, "recheck") == 0)
    {
        const gchar *hash = param_string (params, 0);
        gboolean     ok;
        if (hash == NULL)
        {
            if (result != NULL) *result = NULL;
            return FALSE;
        }
        ok = qbt_post_hashes (self, "/api/v2/torrents/recheck", hash);
        if (result != NULL)
        {
            GVariantBuilder b;
            g_variant_builder_init (&b, G_VARIANT_TYPE ("a{sv}"));
            g_variant_builder_add (&b, "{sv}", "success",
                                   g_variant_new_boolean (ok));
            *result = g_variant_builder_end (&b);
        }
        return ok;
    }

    /* ---- reannounce(hash) ------------------------------------- */
    if (g_strcmp0 (event_name, "reannounce") == 0)
    {
        const gchar *hash = param_string (params, 0);
        gboolean     ok;
        if (hash == NULL)
        {
            if (result != NULL) *result = NULL;
            return FALSE;
        }
        ok = qbt_post_hashes (self, "/api/v2/torrents/reannounce", hash);
        if (result != NULL)
        {
            GVariantBuilder b;
            g_variant_builder_init (&b, G_VARIANT_TYPE ("a{sv}"));
            g_variant_builder_add (&b, "{sv}", "success",
                                   g_variant_new_boolean (ok));
            *result = g_variant_builder_end (&b);
        }
        return ok;
    }

    /* ---- set_category(hash, category) ------------------------- */
    if (g_strcmp0 (event_name, "set_category") == 0)
    {
        const gchar *hash     = param_string (params, 0);
        const gchar *category = param_string (params, 1);
        if (hash == NULL || category == NULL)
        {
            if (result != NULL) *result = NULL;
            return FALSE;
        }
        return handler_set_category (self, hash, category, result);
    }

    /* ---- set_tags(hash, tags) --------------------------------- */
    if (g_strcmp0 (event_name, "set_tags") == 0)
    {
        const gchar *hash = param_string (params, 0);
        const gchar *tags = param_string (params, 1);
        if (hash == NULL || tags == NULL)
        {
            if (result != NULL) *result = NULL;
            return FALSE;
        }
        return handler_set_tags (self, hash, tags, result);
    }

    /* ---- set_location(hash, path) ----------------------------- */
    if (g_strcmp0 (event_name, "set_location") == 0)
    {
        const gchar *hash = param_string (params, 0);
        const gchar *path = param_string (params, 1);
        if (hash == NULL || path == NULL)
        {
            if (result != NULL) *result = NULL;
            return FALSE;
        }
        return handler_set_location (self, hash, path, result);
    }

    /* ---- set_limit(hash, ratio_limit, seeding_time_limit) ------ */
    if (g_strcmp0 (event_name, "set_limit") == 0)
    {
        const gchar *hash   = param_string (params, 0);
        const gchar *ratio  = param_string (params, 1);
        const gchar *stime  = param_string (params, 2);
        if (hash == NULL)
        {
            if (result != NULL) *result = NULL;
            return FALSE;
        }
        return handler_set_limit (self, hash,
                                  ratio  ? ratio  : "-1",
                                  stime  ? stime  : "-1",
                                  result);
    }

    /* ---- set_speed_limit(dl_bytes_per_sec, ul_bytes_per_sec) -- */
    if (g_strcmp0 (event_name, "set_speed_limit") == 0)
    {
        gint64 dl = param_int64 (params, 0);
        gint64 ul = param_int64 (params, 1);
        return handler_set_speed_limit (self, dl, ul, result);
    }

    /* ---- toggle_alt_speed() ----------------------------------- */
    if (g_strcmp0 (event_name, "toggle_alt_speed") == 0)
    {
        guint status = qbt_post_form (self,
                                      "/api/v2/transfer/toggleSpeedLimitsMode",
                                      "", NULL);
        gboolean ok = SOUP_STATUS_IS_SUCCESSFUL (status);
        if (result != NULL)
        {
            GVariantBuilder b;
            g_variant_builder_init (&b, G_VARIANT_TYPE ("a{sv}"));
            g_variant_builder_add (&b, "{sv}", "success",
                                   g_variant_new_boolean (ok));
            *result = g_variant_builder_end (&b);
        }
        return ok;
    }

    /* ---- get_info(hash) --------------------------------------- */
    if (g_strcmp0 (event_name, "get_info") == 0)
    {
        const gchar *hash = param_string (params, 0);
        if (hash == NULL)
        {
            if (result != NULL) *result = NULL;
            return FALSE;
        }
        return handler_get_info (self, hash, result);
    }

    /* ---- get_files(hash) -------------------------------------- */
    if (g_strcmp0 (event_name, "get_files") == 0)
    {
        const gchar *hash = param_string (params, 0);
        if (hash == NULL)
        {
            if (result != NULL) *result = NULL;
            return FALSE;
        }
        return handler_get_files (self, hash, result);
    }

    g_warning ("QbittorrentModule: unsupported handler '%s'", event_name);
    if (result != NULL) *result = NULL;
    return FALSE;
}

static const gchar *const *
pod_qbittorrent_module_get_supported_handlers (PodEventHandler *handler)
{
    (void) handler;
    return qbt_handler_names;
}

static const PodHandlerParamInfo *
pod_qbittorrent_module_get_handler_params (PodEventHandler *handler,
                                           const gchar     *handler_name,
                                           guint           *n_params)
{
    static const PodHandlerParamInfo add_params[] = {
        { "url", "string", "Magnet link or HTTP URL of the torrent", TRUE }
    };
    static const PodHandlerParamInfo delete_params[] = {
        { "hash",         "string",  "Torrent info hash",
          TRUE },
        { "delete_files", "boolean", "Also delete downloaded files (default false)",
          FALSE }
    };
    static const PodHandlerParamInfo hash_params[] = {
        { "hash", "string", "Torrent info hash", TRUE }
    };
    static const PodHandlerParamInfo set_category_params[] = {
        { "hash",     "string", "Torrent info hash", TRUE },
        { "category", "string", "Category name",     TRUE }
    };
    static const PodHandlerParamInfo set_tags_params[] = {
        { "hash", "string", "Torrent info hash",           TRUE },
        { "tags", "string", "Comma-separated tag names",   TRUE }
    };
    static const PodHandlerParamInfo set_location_params[] = {
        { "hash", "string", "Torrent info hash",       TRUE },
        { "path", "string", "New download directory",  TRUE }
    };
    static const PodHandlerParamInfo set_limit_params[] = {
        { "hash",              "string", "Torrent info hash",
          TRUE },
        { "ratio_limit",       "string", "Share ratio limit (-1 = global, -2 = none)",
          FALSE },
        { "seeding_time_limit","string", "Seeding time limit in minutes (-1 = global, -2 = none)",
          FALSE }
    };
    static const PodHandlerParamInfo set_speed_limit_params[] = {
        { "dl_bytes_per_sec", "integer", "Download speed limit in bytes/s (0 = unlimited)",
          TRUE },
        { "ul_bytes_per_sec", "integer", "Upload speed limit in bytes/s (0 = unlimited)",
          TRUE }
    };

    (void) handler;

    if (g_strcmp0 (handler_name, "add") == 0)
    {
        *n_params = G_N_ELEMENTS (add_params);
        return add_params;
    }
    if (g_strcmp0 (handler_name, "delete") == 0)
    {
        *n_params = G_N_ELEMENTS (delete_params);
        return delete_params;
    }
    if (g_strcmp0 (handler_name, "pause")      == 0 ||
        g_strcmp0 (handler_name, "resume")     == 0 ||
        g_strcmp0 (handler_name, "recheck")    == 0 ||
        g_strcmp0 (handler_name, "reannounce") == 0 ||
        g_strcmp0 (handler_name, "get_info")   == 0 ||
        g_strcmp0 (handler_name, "get_files")  == 0)
    {
        *n_params = G_N_ELEMENTS (hash_params);
        return hash_params;
    }
    if (g_strcmp0 (handler_name, "set_category") == 0)
    {
        *n_params = G_N_ELEMENTS (set_category_params);
        return set_category_params;
    }
    if (g_strcmp0 (handler_name, "set_tags") == 0)
    {
        *n_params = G_N_ELEMENTS (set_tags_params);
        return set_tags_params;
    }
    if (g_strcmp0 (handler_name, "set_location") == 0)
    {
        *n_params = G_N_ELEMENTS (set_location_params);
        return set_location_params;
    }
    if (g_strcmp0 (handler_name, "set_limit") == 0)
    {
        *n_params = G_N_ELEMENTS (set_limit_params);
        return set_limit_params;
    }
    if (g_strcmp0 (handler_name, "set_speed_limit") == 0)
    {
        *n_params = G_N_ELEMENTS (set_speed_limit_params);
        return set_speed_limit_params;
    }
    if (g_strcmp0 (handler_name, "toggle_alt_speed") == 0)
    {
        *n_params = 0;
        return NULL;
    }

    *n_params = 0;
    return NULL;
}

static void
pod_qbittorrent_module_event_handler_init (PodEventHandlerInterface *iface)
{
    iface->handle_event           = pod_qbittorrent_module_handle_event;
    iface->get_supported_handlers = pod_qbittorrent_module_get_supported_handlers;
    iface->get_handler_params     = pod_qbittorrent_module_get_handler_params;
}

/* ------------------------------------------------------------------ */
/* PodModule virtual methods                                           */
/* ------------------------------------------------------------------ */

static const gchar *
pod_qbittorrent_module_get_name (PodModule *module)
{
    (void) module;
    return "qbittorrent";
}

static const gchar *
pod_qbittorrent_module_get_description (PodModule *module)
{
    (void) module;
    return "qBittorrent Web API — torrent events and management handlers";
}

static const gchar *
pod_qbittorrent_module_get_config_example (PodModule *module)
{
    (void) module;
    return
        "  qbittorrent:\n"
        "    enabled: true\n"
        "    url: \"http://localhost:8080\"\n"
        "    username: \"admin\"\n"
        "    password: \"${QB_PASSWORD}\"\n"
        "    poll_interval_ms: 5000\n"
        "    stall_threshold_seconds: 300\n"
        "    free_space_threshold_gb: 5\n";
}

static const gchar *
pod_qbittorrent_module_get_help (PodModule *module)
{
    (void) module;
    return
        "CONFIG\n"
        "  qbittorrent:\n"
        "    enabled: true              # Enable module (default false)\n"
        "    url: \"http://localhost:8080\" # qBittorrent Web UI base URL\n"
        "    username: \"admin\"         # Web UI login username\n"
        "    password: \"secret\"        # Web UI login password\n"
        "    poll_interval_ms: 5000     # Delta-sync poll rate (ms)\n"
        "    stall_threshold_seconds: 300 # Seconds before on_torrent_stalled fires\n"
        "    free_space_threshold_gb: 5  # GB below which on_free_space_low fires\n"
        "\n"
        "EVENTS (source)\n"
        "  on_torrent_completed\n"
        "    Fired when a torrent transitions from downloading to seeding.\n"
        "    Data: hash, name, state, save_path, category, tags, size (int64),\n"
        "          dlspeed, upspeed, eta, num_seeds, num_leechs (int64),\n"
        "          progress, ratio (double)\n"
        "\n"
        "  on_torrent_added\n"
        "    Fired when a new torrent is first seen in the Web UI.\n"
        "    Data: same fields as on_torrent_completed\n"
        "\n"
        "  on_torrent_removed\n"
        "    Fired when a torrent is deleted.\n"
        "    Data: hash (string)\n"
        "\n"
        "  on_torrent_error\n"
        "    Fired when a torrent enters 'error' or 'missingFiles' state.\n"
        "    Data: same fields as on_torrent_completed\n"
        "\n"
        "  on_torrent_stalled\n"
        "    Fired once when a torrent has been in stalledDL/stalledUP for\n"
        "    at least stall_threshold_seconds.\n"
        "    Data: same fields as on_torrent_completed\n"
        "\n"
        "  on_free_space_low\n"
        "    Fired once when free disk space drops below free_space_threshold_gb.\n"
        "    Re-arms after disk space recovers above the threshold.\n"
        "    Data: free_space_bytes (int64), threshold_bytes (uint64)\n"
        "\n"
        "HANDLERS\n"
        "  add(url)\n"
        "    Add a torrent by magnet link or HTTP URL.\n"
        "    Returns: success (boolean)\n"
        "\n"
        "  delete(hash [, delete_files=false])\n"
        "    Remove a torrent; optionally delete downloaded files.\n"
        "    Returns: success (boolean)\n"
        "\n"
        "  pause(hash)\n"
        "    Pause a torrent.\n"
        "    Returns: success (boolean)\n"
        "\n"
        "  resume(hash)\n"
        "    Resume a paused torrent.\n"
        "    Returns: success (boolean)\n"
        "\n"
        "  recheck(hash)\n"
        "    Force a hash re-check of the torrent's downloaded data.\n"
        "    Returns: success (boolean)\n"
        "\n"
        "  reannounce(hash)\n"
        "    Re-announce to all trackers immediately.\n"
        "    Returns: success (boolean)\n"
        "\n"
        "  set_category(hash, category)\n"
        "    Assign the torrent to a category.\n"
        "    Returns: success (boolean)\n"
        "\n"
        "  set_tags(hash, tags)\n"
        "    Add comma-separated tags to the torrent.\n"
        "    Returns: success (boolean)\n"
        "\n"
        "  set_location(hash, path)\n"
        "    Move the torrent's save directory.\n"
        "    Returns: success (boolean)\n"
        "\n"
        "  set_limit(hash [, ratio_limit [, seeding_time_limit]])\n"
        "    Set per-torrent share ratio and/or seeding time limits.\n"
        "    Use -1 for global default, -2 for unlimited.\n"
        "    Returns: success (boolean)\n"
        "\n"
        "  set_speed_limit(dl_bytes_per_sec, ul_bytes_per_sec)\n"
        "    Set global download/upload speed limits. 0 = unlimited.\n"
        "    Returns: success (boolean)\n"
        "\n"
        "  toggle_alt_speed()\n"
        "    Toggle alternative (turtle-mode) speed limits.\n"
        "    Returns: success (boolean)\n"
        "\n"
        "  get_info(hash)\n"
        "    Fetch full torrent metadata. Useful for getting save_path\n"
        "    in pipeline bindings.\n"
        "    Returns: hash, name, state, save_path, category, tags, size,\n"
        "             dlspeed, upspeed, eta, num_seeds, num_leechs,\n"
        "             progress, ratio\n"
        "\n"
        "  get_files(hash)\n"
        "    Fetch the file list for a torrent. Each file includes name,\n"
        "    size, progress, save_path, and full_path (save_path + name).\n"
        "    Returns: hash, save_path, files (av of a{sv})\n"
        "\n"
        "EXAMPLES\n"
        "  # Post-download: process completed TV downloads with filebot\n"
        "  var qbt = qbittorrent->new();\n"
        "  qbt->on_torrent_completed with category=\"tv\" =>\n"
        "      shell->exec(\"filebot -script fn:amc '{pipe->save_path}'\") |\n"
        "      discord->send(\"Finished: {pipe->name}\");\n"
        "\n"
        "  # Auto-cleanup after seeding ratio reached\n"
        "  qbt->on_torrent_completed =>\n"
        "      qbittorrent->set_limit(\"{pipe->hash}\", \"2.0\", \"-1\");\n"
        "\n"
        "  # Stall recovery — reannounce stuck torrents\n"
        "  qbt->on_torrent_stalled =>\n"
        "      qbittorrent->reannounce(\"{pipe->hash}\");\n"
        "\n"
        "  # Night throttle via cron\n"
        "  cron->on_tick(\"0 22 * * *\") => qbittorrent->toggle_alt_speed();\n"
        "  cron->on_tick(\"0 8 * * *\")  => qbittorrent->toggle_alt_speed();\n"
        "\n"
        "  # Pipeline file location for post-processing\n"
        "  qbt->on_torrent_completed =>\n"
        "      qbittorrent->get_files(\"{pipe->hash}\") |\n"
        "      shell->exec(\"process_file '{pipe->save_path}'\");\n"
        "\n"
        "NOTES\n"
        "  - Uses the qBittorrent Web API v2 delta-sync endpoint for efficient\n"
        "    polling; only changed torrent fields are returned each cycle.\n"
        "  - Session cookies are managed automatically; the module re-authenticates\n"
        "    if the session expires (HTTP 403).\n"
        "  - on_torrent_stalled fires once per stall episode; the timer resets\n"
        "    when the torrent leaves the stalled state.\n";
}

static gboolean
pod_qbittorrent_module_activate (PodModule *module)
{
    (void) module;
    return TRUE;
}

static void
pod_qbittorrent_module_deactivate (PodModule *module)
{
    pod_qbittorrent_module_stop (POD_EVENT_SOURCE (module));
}

static void
pod_qbittorrent_module_configure (PodModule *module,
                                  gpointer   config)
{
    PodQbittorrentModule  *self;
    PodConfig             *cfg;
    PodQbittorrentConfig  *qc;

    if (config == NULL)
        return;

    self = POD_QBITTORRENT_MODULE (module);
    cfg  = POD_CONFIG (config);
    qc   = &cfg->modules.qbittorrent;

    g_free (self->url);
    self->url = g_strdup (qc->url ? qc->url : DEFAULT_URL);

    g_free (self->username);
    self->username = g_strdup (qc->username ? qc->username : DEFAULT_USERNAME);

    g_free (self->password);
    self->password = qc->password ? g_strdup (qc->password) : NULL;

    self->poll_interval_ms       = qc->poll_interval_ms > 0
                                   ? qc->poll_interval_ms
                                   : DEFAULT_POLL_INTERVAL_MS;
    self->stall_threshold_seconds = qc->stall_threshold_seconds > 0
                                    ? qc->stall_threshold_seconds
                                    : DEFAULT_STALL_THRESHOLD_S;
    self->free_space_threshold_bytes =
        (qc->free_space_threshold_gb > 0)
        ? (guint64) qc->free_space_threshold_gb * 1024 * 1024 * 1024
        : (guint64) DEFAULT_FREE_SPACE_THRESHOLD_G * 1024 * 1024 * 1024;

    /* Force re-login after config change */
    self->logged_in = FALSE;
}

static PodModule *
pod_qbittorrent_module_create_instance (PodModule   *self,
                                        const gchar *constructor_name,
                                        GPtrArray   *constructor_args)
{
    (void) self;
    (void) constructor_name;
    (void) constructor_args;
    return POD_MODULE (pod_qbittorrent_module_new ());
}

/* ------------------------------------------------------------------ */
/* GObject lifecycle                                                   */
/* ------------------------------------------------------------------ */

static void
pod_qbittorrent_module_dispose (GObject *object)
{
    PodQbittorrentModule *self = POD_QBITTORRENT_MODULE (object);

    pod_qbittorrent_module_stop (POD_EVENT_SOURCE (self));
    g_clear_object (&self->session);

    G_OBJECT_CLASS (pod_qbittorrent_module_parent_class)->dispose (object);
}

static void
pod_qbittorrent_module_finalize (GObject *object)
{
    PodQbittorrentModule *self = POD_QBITTORRENT_MODULE (object);

    g_free (self->url);
    g_free (self->username);
    g_free (self->password);
    g_hash_table_unref (self->known_states);
    g_hash_table_unref (self->stall_times);

    G_OBJECT_CLASS (pod_qbittorrent_module_parent_class)->finalize (object);
}

static void
pod_qbittorrent_module_class_init (PodQbittorrentModuleClass *klass)
{
    GObjectClass   *object_class = G_OBJECT_CLASS (klass);
    PodModuleClass *module_class = POD_MODULE_CLASS (klass);

    object_class->dispose  = pod_qbittorrent_module_dispose;
    object_class->finalize = pod_qbittorrent_module_finalize;

    module_class->get_name           = pod_qbittorrent_module_get_name;
    module_class->get_description    = pod_qbittorrent_module_get_description;
    module_class->get_config_example = pod_qbittorrent_module_get_config_example;
    module_class->get_help           = pod_qbittorrent_module_get_help;
    module_class->activate           = pod_qbittorrent_module_activate;
    module_class->deactivate         = pod_qbittorrent_module_deactivate;
    module_class->configure          = pod_qbittorrent_module_configure;
    module_class->create_instance    = pod_qbittorrent_module_create_instance;
}

static void
pod_qbittorrent_module_init (PodQbittorrentModule *self)
{
    self->url                      = g_strdup (DEFAULT_URL);
    self->username                 = g_strdup (DEFAULT_USERNAME);
    self->password                 = NULL;
    self->poll_interval_ms         = DEFAULT_POLL_INTERVAL_MS;
    self->stall_threshold_seconds  = DEFAULT_STALL_THRESHOLD_S;
    self->free_space_threshold_bytes =
        (guint64) DEFAULT_FREE_SPACE_THRESHOLD_G * 1024 * 1024 * 1024;

    self->session              = NULL;
    self->logged_in            = FALSE;
    self->timer_source         = NULL;
    self->last_rid             = 0;
    self->free_space_low_fired = FALSE;

    self->known_states = g_hash_table_new_full (g_str_hash, g_str_equal,
                                                g_free, g_free);
    self->stall_times  = g_hash_table_new_full (g_str_hash, g_str_equal,
                                                g_free, g_free);
}

/* ------------------------------------------------------------------ */
/* Public constructor + module entry point                             */
/* ------------------------------------------------------------------ */

PodQbittorrentModule *
pod_qbittorrent_module_new (void)
{
    return g_object_new (POD_TYPE_QBITTORRENT_MODULE, NULL);
}

/*
 * Stamps this .so with the module ABI it was compiled against, so an
 * engine loading a stale copy of it can refuse rather than register a
 * GType whose class struct is a different shape.
 */
POD_MODULE_DECLARE_ABI()

G_MODULE_EXPORT GType
pod_module_register (void)
{
    return POD_TYPE_QBITTORRENT_MODULE;
}
