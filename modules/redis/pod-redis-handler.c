/*
 * pod-redis-handler.c - Redis command handler
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Implements SET, GET, PUBLISH, DEL, EXPIRE, LPUSH, RPUSH, LRANGE,
 * HSET, HGET, HDEL, INCR, KEYS and the subscribe/psubscribe actions.
 * Each command handler opens a fresh connection (except subscribe/
 * psubscribe which operate on the persistent sub_conn).
 */

#include <podomation.h>
#include <string.h>
#include <stdlib.h>

#include "pod-redis-private.h"

/* --- Supported handler names --- */

static const gchar *handler_events[] = {
    "subscribe",
    "psubscribe",
    "publish",
    "set",
    "get",
    "del",
    "expire",
    "lpush",
    "rpush",
    "lrange",
    "hset",
    "hget",
    "hdel",
    "incr",
    "keys",
    NULL
};

/* --- Fresh-connection helper --- */

/*
 * open_cmd_conn:
 * Open a fresh connection for a one-shot command. Caller must
 * redis_conn_free() it when done.
 */
static RedisConn *
open_cmd_conn(PodRedisModule *self, GError **error)
{
    return redis_connect(self, error);
}

/* --- Handler: subscribe --- */

static gboolean
handle_subscribe(PodRedisModule *self,
                 GVariant       *event_data,
                 GVariant       *params,
                 GVariant      **result)
{
    const gchar  *channels_str = NULL;
    gchar       **channels;
    gboolean      lost;
    gint          i;

    (void)event_data;

    if (params != NULL)
        channels_str = pod_params_get_string_or(params, "channels", 0, channels_str);

    if (channels_str == NULL || channels_str[0] == '\0')
    {
        g_warning("redis: subscribe requires 'channels' param");
        return FALSE;
    }

    channels = g_strsplit(channels_str, ",", -1);

    g_mutex_lock(&self->sub_mutex);

    for (i = 0; channels[i] != NULL; i++)
    {
        gchar       *ch = g_strstrip(g_strdup(channels[i]));
        const gchar *args[2];
        GError      *error = NULL;

        /* Track it */
        self->subscribed_channels = g_list_append(
            self->subscribed_channels, g_strdup(ch));

        /* Send immediately if the connection is up */
        if (self->sub_conn != NULL && self->running && !self->sub_lost)
        {
            args[0] = "SUBSCRIBE";
            args[1] = ch;

            /* The answer is the reading thread's, as on_subscribe_ok. */
            if (!redis_send(self->sub_conn, args, 2, &error))
            {
                g_warning("redis: SUBSCRIBE '%s' failed: %s",
                          ch, error->message);
                g_clear_error(&error);
            }
        }

        g_free(ch);
    }

    lost = self->running && self->sub_lost;
    g_mutex_unlock(&self->sub_mutex);
    g_strfreev(channels);

    if (lost)
    {
        g_warning("redis: subscribe: the subscription connection is lost; it "
                  "is opened again when the pod is started again");
        return FALSE;
    }

    if (result != NULL)
        *result = g_variant_new_parsed("{'success': <true>}");

    return TRUE;
}

/* --- Handler: psubscribe --- */

static gboolean
handle_psubscribe(PodRedisModule *self,
                  GVariant       *event_data,
                  GVariant       *params,
                  GVariant      **result)
{
    const gchar  *patterns_str = NULL;
    gchar       **patterns;
    gboolean      lost;
    gint          i;

    (void)event_data;

    if (params != NULL)
        patterns_str = pod_params_get_string_or(params, "patterns", 0, patterns_str);

    if (patterns_str == NULL || patterns_str[0] == '\0')
    {
        g_warning("redis: psubscribe requires 'patterns' param");
        return FALSE;
    }

    patterns = g_strsplit(patterns_str, ",", -1);

    g_mutex_lock(&self->sub_mutex);

    for (i = 0; patterns[i] != NULL; i++)
    {
        gchar       *pat = g_strstrip(g_strdup(patterns[i]));
        const gchar *args[2];
        GError      *error = NULL;

        self->subscribed_patterns = g_list_append(
            self->subscribed_patterns, g_strdup(pat));

        if (self->sub_conn != NULL && self->running && !self->sub_lost)
        {
            args[0] = "PSUBSCRIBE";
            args[1] = pat;

            /* The answer is the reading thread's, as on_subscribe_ok. */
            if (!redis_send(self->sub_conn, args, 2, &error))
            {
                g_warning("redis: PSUBSCRIBE '%s' failed: %s",
                          pat, error->message);
                g_clear_error(&error);
            }
        }

        g_free(pat);
    }

    lost = self->running && self->sub_lost;
    g_mutex_unlock(&self->sub_mutex);
    g_strfreev(patterns);

    if (lost)
    {
        g_warning("redis: psubscribe: the subscription connection is lost; it "
                  "is opened again when the pod is started again");
        return FALSE;
    }

    if (result != NULL)
        *result = g_variant_new_parsed("{'success': <true>}");

    return TRUE;
}

/* --- Handler: publish --- */

static gboolean
handle_publish(PodRedisModule *self,
               GVariant       *event_data,
               GVariant       *params,
               GVariant      **result)
{
    const gchar *channel = NULL;
    const gchar *message = NULL;
    const gchar *args[3];
    RedisConn   *conn;
    GError      *error = NULL;
    gchar       *reply;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
    {
        channel = pod_params_get_string_or(params, "channel", 0, channel);
        message = pod_params_get_string_or(params, "message", 1, message);
    }

    if (channel == NULL || channel[0] == '\0')
    {
        g_warning("redis: publish requires 'channel' param");
        return FALSE;
    }
    if (message == NULL)
        message = "";

    conn = open_cmd_conn(self, &error);
    if (conn == NULL)
    {
        g_warning("redis: publish connect failed: %s",
                  error ? error->message : "unknown");
        g_clear_error(&error);
        return FALSE;
    }

    args[0] = "PUBLISH";
    args[1] = channel;
    args[2] = message;

    reply = redis_command(conn, args, 3, &error);
    redis_conn_free(conn);

    ok = (reply != NULL);

    if (ok && result != NULL)
    {
        GVariantBuilder rb;
        gint64          receivers;

        receivers = (gint64)strtol(reply, NULL, 10);
        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        g_variant_builder_add(&rb, "{sv}", "receivers",
                              g_variant_new_int64(receivers));
        *result = g_variant_builder_end(&rb);
    }
    else if (!ok)
    {
        g_warning("redis: PUBLISH failed: %s",
                  error ? error->message : "unknown");
        g_clear_error(&error);
    }

    g_free(reply);
    return ok;
}

/* --- Handler: set --- */

static gboolean
handle_set(PodRedisModule *self,
           GVariant       *event_data,
           GVariant       *params,
           GVariant      **result)
{
    const gchar *key    = NULL;
    const gchar *value  = NULL;
    gint64       expire = 0;
    RedisConn   *conn;
    GError      *error = NULL;
    gchar       *reply;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
    {
        key = pod_params_get_string_or(params, "key", 0, key);
        value = pod_params_get_string_or(params, "value", 1, value);
        expire = pod_params_get_int64(params, "expire_seconds", 2, expire);
    }

    if (key == NULL || key[0] == '\0')
    {
        g_warning("redis: set requires 'key' param");
        return FALSE;
    }
    if (value == NULL)
        value = "";

    conn = open_cmd_conn(self, &error);
    if (conn == NULL)
    {
        g_warning("redis: set connect failed: %s",
                  error ? error->message : "unknown");
        g_clear_error(&error);
        return FALSE;
    }

    if (expire > 0)
    {
        const gchar *args[5];
        gchar        exp_str[32];

        g_snprintf(exp_str, sizeof(exp_str), "%" G_GINT64_FORMAT, expire);
        args[0] = "SET";
        args[1] = key;
        args[2] = value;
        args[3] = "EX";
        args[4] = exp_str;

        reply = redis_command(conn, args, 5, &error);
    }
    else
    {
        const gchar *args[3];

        args[0] = "SET";
        args[1] = key;
        args[2] = value;

        reply = redis_command(conn, args, 3, &error);
    }

    redis_conn_free(conn);

    ok = (reply != NULL && g_strcmp0(reply, "OK") == 0);

    if (ok && result != NULL)
        *result = g_variant_new_parsed("{'success': <true>}");
    else if (!ok)
    {
        g_warning("redis: SET failed: %s",
                  error ? error->message : (reply ? reply : "unknown"));
        g_clear_error(&error);
    }

    g_free(reply);
    return ok;
}

/* --- Handler: get --- */

static gboolean
handle_get(PodRedisModule *self,
           GVariant       *event_data,
           GVariant       *params,
           GVariant      **result)
{
    const gchar *key = NULL;
    const gchar *args[2];
    RedisConn   *conn;
    GError      *error = NULL;
    gchar       *reply;

    (void)event_data;

    if (params != NULL)
        key = pod_params_get_string_or(params, "key", 0, key);

    if (key == NULL || key[0] == '\0')
    {
        g_warning("redis: get requires 'key' param");
        return FALSE;
    }

    conn = open_cmd_conn(self, &error);
    if (conn == NULL)
    {
        g_warning("redis: get connect failed: %s",
                  error ? error->message : "unknown");
        g_clear_error(&error);
        return FALSE;
    }

    args[0] = "GET";
    args[1] = key;

    reply = redis_command(conn, args, 2, &error);
    redis_conn_free(conn);

    if (reply == NULL)
    {
        g_warning("redis: GET failed: %s",
                  error ? error->message : "unknown");
        g_clear_error(&error);
        return FALSE;
    }

    if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        /* Empty string = nil reply; only add 'value' if non-empty */
        if (reply[0] != '\0')
            g_variant_builder_add(&rb, "{sv}", "value",
                                  pod_variant_new_string_lossy(reply));
        *result = g_variant_builder_end(&rb);
    }

    g_free(reply);
    return TRUE;
}

/* --- Handler: del --- */

static gboolean
handle_del(PodRedisModule *self,
           GVariant       *event_data,
           GVariant       *params,
           GVariant      **result)
{
    const gchar  *keys_str = NULL;
    gchar       **keys;
    gint          nkeys;
    const gchar **args;
    gint          i;
    RedisConn    *conn;
    GError       *error = NULL;
    gchar        *reply;
    gboolean      ok;

    (void)event_data;

    if (params != NULL)
        keys_str = pod_params_get_string_or(params, "keys", 0, keys_str);

    if (keys_str == NULL || keys_str[0] == '\0')
    {
        g_warning("redis: del requires 'keys' param");
        return FALSE;
    }

    keys  = g_strsplit(keys_str, ",", -1);
    nkeys = g_strv_length(keys);

    args = g_new(const gchar *, nkeys + 1);
    args[0] = "DEL";
    for (i = 0; i < nkeys; i++)
        args[i + 1] = g_strstrip(keys[i]);

    conn = open_cmd_conn(self, &error);
    if (conn == NULL)
    {
        g_warning("redis: del connect failed: %s",
                  error ? error->message : "unknown");
        g_clear_error(&error);
        g_strfreev(keys);
        g_free(args);
        return FALSE;
    }

    reply = redis_command(conn, args, nkeys + 1, &error);
    redis_conn_free(conn);
    g_strfreev(keys);
    g_free(args);

    ok = (reply != NULL);

    if (ok && result != NULL)
    {
        GVariantBuilder rb;
        gint64          deleted;

        deleted = (gint64)strtol(reply, NULL, 10);
        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        g_variant_builder_add(&rb, "{sv}", "deleted",
                              g_variant_new_int64(deleted));
        *result = g_variant_builder_end(&rb);
    }
    else if (!ok)
    {
        g_warning("redis: DEL failed: %s",
                  error ? error->message : "unknown");
        g_clear_error(&error);
    }

    g_free(reply);
    return ok;
}

/* --- Handler: expire --- */

static gboolean
handle_expire(PodRedisModule *self,
              GVariant       *event_data,
              GVariant       *params,
              GVariant      **result)
{
    const gchar *key     = NULL;
    gint64       seconds = 0;
    const gchar *args[3];
    gchar        sec_str[32];
    RedisConn   *conn;
    GError      *error = NULL;
    gchar       *reply;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
    {
        key = pod_params_get_string_or(params, "key", 0, key);
        seconds = pod_params_get_int64(params, "seconds", 1, seconds);
    }

    if (key == NULL || key[0] == '\0')
    {
        g_warning("redis: expire requires 'key' param");
        return FALSE;
    }

    g_snprintf(sec_str, sizeof(sec_str), "%" G_GINT64_FORMAT, seconds);

    conn = open_cmd_conn(self, &error);
    if (conn == NULL)
    {
        g_warning("redis: expire connect failed: %s",
                  error ? error->message : "unknown");
        g_clear_error(&error);
        return FALSE;
    }

    args[0] = "EXPIRE";
    args[1] = key;
    args[2] = sec_str;

    reply = redis_command(conn, args, 3, &error);
    redis_conn_free(conn);

    ok = (reply != NULL);

    if (ok && result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(ok));
        *result = g_variant_builder_end(&rb);
    }
    else if (!ok)
    {
        g_warning("redis: EXPIRE failed: %s",
                  error ? error->message : "unknown");
        g_clear_error(&error);
    }

    g_free(reply);
    return ok;
}

/* --- Handler: lpush --- */

static gboolean
handle_lpush(PodRedisModule *self,
             GVariant       *event_data,
             GVariant       *params,
             GVariant      **result)
{
    const gchar *key   = NULL;
    const gchar *value = NULL;
    const gchar *args[3];
    RedisConn   *conn;
    GError      *error = NULL;
    gchar       *reply;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
    {
        key = pod_params_get_string_or(params, "key", 0, key);
        value = pod_params_get_string_or(params, "value", 1, value);
    }

    if (key == NULL || key[0] == '\0')
    {
        g_warning("redis: lpush requires 'key' param");
        return FALSE;
    }
    if (value == NULL)
        value = "";

    conn = open_cmd_conn(self, &error);
    if (conn == NULL)
    {
        g_warning("redis: lpush connect failed: %s",
                  error ? error->message : "unknown");
        g_clear_error(&error);
        return FALSE;
    }

    args[0] = "LPUSH";
    args[1] = key;
    args[2] = value;

    reply = redis_command(conn, args, 3, &error);
    redis_conn_free(conn);

    ok = (reply != NULL);

    if (ok && result != NULL)
    {
        GVariantBuilder rb;
        gint64          length;

        length = (gint64)strtol(reply, NULL, 10);
        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        g_variant_builder_add(&rb, "{sv}", "length",
                              g_variant_new_int64(length));
        *result = g_variant_builder_end(&rb);
    }
    else if (!ok)
    {
        g_warning("redis: LPUSH failed: %s",
                  error ? error->message : "unknown");
        g_clear_error(&error);
    }

    g_free(reply);
    return ok;
}

/* --- Handler: rpush --- */

static gboolean
handle_rpush(PodRedisModule *self,
             GVariant       *event_data,
             GVariant       *params,
             GVariant      **result)
{
    const gchar *key   = NULL;
    const gchar *value = NULL;
    const gchar *args[3];
    RedisConn   *conn;
    GError      *error = NULL;
    gchar       *reply;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
    {
        key = pod_params_get_string_or(params, "key", 0, key);
        value = pod_params_get_string_or(params, "value", 1, value);
    }

    if (key == NULL || key[0] == '\0')
    {
        g_warning("redis: rpush requires 'key' param");
        return FALSE;
    }
    if (value == NULL)
        value = "";

    conn = open_cmd_conn(self, &error);
    if (conn == NULL)
    {
        g_warning("redis: rpush connect failed: %s",
                  error ? error->message : "unknown");
        g_clear_error(&error);
        return FALSE;
    }

    args[0] = "RPUSH";
    args[1] = key;
    args[2] = value;

    reply = redis_command(conn, args, 3, &error);
    redis_conn_free(conn);

    ok = (reply != NULL);

    if (ok && result != NULL)
    {
        GVariantBuilder rb;
        gint64          length;

        length = (gint64)strtol(reply, NULL, 10);
        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        g_variant_builder_add(&rb, "{sv}", "length",
                              g_variant_new_int64(length));
        *result = g_variant_builder_end(&rb);
    }
    else if (!ok)
    {
        g_warning("redis: RPUSH failed: %s",
                  error ? error->message : "unknown");
        g_clear_error(&error);
    }

    g_free(reply);
    return ok;
}

/* --- Handler: lrange --- */

static gboolean
handle_lrange(PodRedisModule *self,
              GVariant       *event_data,
              GVariant       *params,
              GVariant      **result)
{
    const gchar *key   = NULL;
    gint64       start = 0;
    gint64       stop  = -1;
    const gchar *args[4];
    gchar        start_str[32];
    gchar        stop_str[32];
    RedisConn   *conn;
    GError      *error = NULL;
    gchar       *reply;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
    {
        key = pod_params_get_string_or(params, "key", 0, key);
        start = pod_params_get_int64(params, "start", 1, start);
        stop = pod_params_get_int64(params, "stop", 2, stop);
    }

    if (key == NULL || key[0] == '\0')
    {
        g_warning("redis: lrange requires 'key' param");
        return FALSE;
    }

    g_snprintf(start_str, sizeof(start_str), "%" G_GINT64_FORMAT, start);
    g_snprintf(stop_str,  sizeof(stop_str),  "%" G_GINT64_FORMAT, stop);

    conn = open_cmd_conn(self, &error);
    if (conn == NULL)
    {
        g_warning("redis: lrange connect failed: %s",
                  error ? error->message : "unknown");
        g_clear_error(&error);
        return FALSE;
    }

    args[0] = "LRANGE";
    args[1] = key;
    args[2] = start_str;
    args[3] = stop_str;

    reply = redis_command(conn, args, 4, &error);
    redis_conn_free(conn);

    ok = (reply != NULL);

    if (ok && result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        g_variant_builder_add(&rb, "{sv}", "response",
                              pod_variant_new_string_lossy(reply));
        *result = g_variant_builder_end(&rb);
    }
    else if (!ok)
    {
        g_warning("redis: LRANGE failed: %s",
                  error ? error->message : "unknown");
        g_clear_error(&error);
    }

    g_free(reply);
    return ok;
}

/* --- Handler: hset --- */

static gboolean
handle_hset(PodRedisModule *self,
            GVariant       *event_data,
            GVariant       *params,
            GVariant      **result)
{
    const gchar *key   = NULL;
    const gchar *field = NULL;
    const gchar *value = NULL;
    const gchar *args[4];
    RedisConn   *conn;
    GError      *error = NULL;
    gchar       *reply;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
    {
        key = pod_params_get_string_or(params, "key", 0, key);
        field = pod_params_get_string_or(params, "field", 1, field);
        value = pod_params_get_string_or(params, "value", 2, value);
    }

    if (key == NULL || key[0] == '\0' || field == NULL || field[0] == '\0')
    {
        g_warning("redis: hset requires 'key' and 'field' params");
        return FALSE;
    }
    if (value == NULL)
        value = "";

    conn = open_cmd_conn(self, &error);
    if (conn == NULL)
    {
        g_warning("redis: hset connect failed: %s",
                  error ? error->message : "unknown");
        g_clear_error(&error);
        return FALSE;
    }

    args[0] = "HSET";
    args[1] = key;
    args[2] = field;
    args[3] = value;

    reply = redis_command(conn, args, 4, &error);
    redis_conn_free(conn);

    ok = (reply != NULL);

    if (ok && result != NULL)
        *result = g_variant_new_parsed("{'success': <true>}");
    else if (!ok)
    {
        g_warning("redis: HSET failed: %s",
                  error ? error->message : "unknown");
        g_clear_error(&error);
    }

    g_free(reply);
    return ok;
}

/* --- Handler: hget --- */

static gboolean
handle_hget(PodRedisModule *self,
            GVariant       *event_data,
            GVariant       *params,
            GVariant      **result)
{
    const gchar *key   = NULL;
    const gchar *field = NULL;
    const gchar *args[3];
    RedisConn   *conn;
    GError      *error = NULL;
    gchar       *reply;

    (void)event_data;

    if (params != NULL)
    {
        key = pod_params_get_string_or(params, "key", 0, key);
        field = pod_params_get_string_or(params, "field", 1, field);
    }

    if (key == NULL || key[0] == '\0' || field == NULL || field[0] == '\0')
    {
        g_warning("redis: hget requires 'key' and 'field' params");
        return FALSE;
    }

    conn = open_cmd_conn(self, &error);
    if (conn == NULL)
    {
        g_warning("redis: hget connect failed: %s",
                  error ? error->message : "unknown");
        g_clear_error(&error);
        return FALSE;
    }

    args[0] = "HGET";
    args[1] = key;
    args[2] = field;

    reply = redis_command(conn, args, 3, &error);
    redis_conn_free(conn);

    if (reply == NULL)
    {
        g_warning("redis: HGET failed: %s",
                  error ? error->message : "unknown");
        g_clear_error(&error);
        return FALSE;
    }

    if (result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        if (reply[0] != '\0')
            g_variant_builder_add(&rb, "{sv}", "value",
                                  pod_variant_new_string_lossy(reply));
        *result = g_variant_builder_end(&rb);
    }

    g_free(reply);
    return TRUE;
}

/* --- Handler: hdel --- */

static gboolean
handle_hdel(PodRedisModule *self,
            GVariant       *event_data,
            GVariant       *params,
            GVariant      **result)
{
    const gchar *key   = NULL;
    const gchar *field = NULL;
    const gchar *args[3];
    RedisConn   *conn;
    GError      *error = NULL;
    gchar       *reply;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
    {
        key = pod_params_get_string_or(params, "key", 0, key);
        field = pod_params_get_string_or(params, "field", 1, field);
    }

    if (key == NULL || key[0] == '\0' || field == NULL || field[0] == '\0')
    {
        g_warning("redis: hdel requires 'key' and 'field' params");
        return FALSE;
    }

    conn = open_cmd_conn(self, &error);
    if (conn == NULL)
    {
        g_warning("redis: hdel connect failed: %s",
                  error ? error->message : "unknown");
        g_clear_error(&error);
        return FALSE;
    }

    args[0] = "HDEL";
    args[1] = key;
    args[2] = field;

    reply = redis_command(conn, args, 3, &error);
    redis_conn_free(conn);

    ok = (reply != NULL);

    if (ok && result != NULL)
    {
        GVariantBuilder rb;
        gint64          deleted;

        deleted = (gint64)strtol(reply, NULL, 10);
        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        g_variant_builder_add(&rb, "{sv}", "deleted",
                              g_variant_new_int64(deleted));
        *result = g_variant_builder_end(&rb);
    }
    else if (!ok)
    {
        g_warning("redis: HDEL failed: %s",
                  error ? error->message : "unknown");
        g_clear_error(&error);
    }

    g_free(reply);
    return ok;
}

/* --- Handler: incr --- */

static gboolean
handle_incr(PodRedisModule *self,
            GVariant       *event_data,
            GVariant       *params,
            GVariant      **result)
{
    const gchar *key = NULL;
    const gchar *args[2];
    RedisConn   *conn;
    GError      *error = NULL;
    gchar       *reply;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
        key = pod_params_get_string_or(params, "key", 0, key);

    if (key == NULL || key[0] == '\0')
    {
        g_warning("redis: incr requires 'key' param");
        return FALSE;
    }

    conn = open_cmd_conn(self, &error);
    if (conn == NULL)
    {
        g_warning("redis: incr connect failed: %s",
                  error ? error->message : "unknown");
        g_clear_error(&error);
        return FALSE;
    }

    args[0] = "INCR";
    args[1] = key;

    reply = redis_command(conn, args, 2, &error);
    redis_conn_free(conn);

    ok = (reply != NULL);

    if (ok && result != NULL)
    {
        GVariantBuilder rb;
        gint64          val;

        val = (gint64)strtol(reply, NULL, 10);
        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        g_variant_builder_add(&rb, "{sv}", "value",
                              g_variant_new_int64(val));
        *result = g_variant_builder_end(&rb);
    }
    else if (!ok)
    {
        g_warning("redis: INCR failed: %s",
                  error ? error->message : "unknown");
        g_clear_error(&error);
    }

    g_free(reply);
    return ok;
}

/* --- Handler: keys --- */

static gboolean
handle_keys(PodRedisModule *self,
            GVariant       *event_data,
            GVariant       *params,
            GVariant      **result)
{
    const gchar *pattern = NULL;
    const gchar *args[2];
    RedisConn   *conn;
    GError      *error = NULL;
    gchar       *reply;
    gboolean     ok;

    (void)event_data;

    if (params != NULL)
        pattern = pod_params_get_string_or(params, "pattern", 0, pattern);

    if (pattern == NULL || pattern[0] == '\0')
        pattern = "*";

    conn = open_cmd_conn(self, &error);
    if (conn == NULL)
    {
        g_warning("redis: keys connect failed: %s",
                  error ? error->message : "unknown");
        g_clear_error(&error);
        return FALSE;
    }

    args[0] = "KEYS";
    args[1] = pattern;

    reply = redis_command(conn, args, 2, &error);
    redis_conn_free(conn);

    ok = (reply != NULL);

    if (ok && result != NULL)
    {
        GVariantBuilder rb;

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        g_variant_builder_add(&rb, "{sv}", "response",
                              pod_variant_new_string_lossy(reply));
        *result = g_variant_builder_end(&rb);
    }
    else if (!ok)
    {
        g_warning("redis: KEYS failed: %s",
                  error ? error->message : "unknown");
        g_clear_error(&error);
    }

    g_free(reply);
    return ok;
}

/* --- Main handler dispatch --- */

static gboolean
pod_redis_module_handle_event(PodEventHandler *handler,
                              const gchar     *event_name,
                              GVariant        *event_data,
                              GVariant        *params,
                              GVariant       **result)
{
    PodRedisModule *self = POD_REDIS_MODULE(handler);

    if (g_strcmp0(event_name, "subscribe") == 0)
        return handle_subscribe(self, event_data, params, result);

    if (g_strcmp0(event_name, "psubscribe") == 0)
        return handle_psubscribe(self, event_data, params, result);

    if (g_strcmp0(event_name, "publish") == 0)
        return handle_publish(self, event_data, params, result);

    if (g_strcmp0(event_name, "set") == 0)
        return handle_set(self, event_data, params, result);

    if (g_strcmp0(event_name, "get") == 0)
        return handle_get(self, event_data, params, result);

    if (g_strcmp0(event_name, "del") == 0)
        return handle_del(self, event_data, params, result);

    if (g_strcmp0(event_name, "expire") == 0)
        return handle_expire(self, event_data, params, result);

    if (g_strcmp0(event_name, "lpush") == 0)
        return handle_lpush(self, event_data, params, result);

    if (g_strcmp0(event_name, "rpush") == 0)
        return handle_rpush(self, event_data, params, result);

    if (g_strcmp0(event_name, "lrange") == 0)
        return handle_lrange(self, event_data, params, result);

    if (g_strcmp0(event_name, "hset") == 0)
        return handle_hset(self, event_data, params, result);

    if (g_strcmp0(event_name, "hget") == 0)
        return handle_hget(self, event_data, params, result);

    if (g_strcmp0(event_name, "hdel") == 0)
        return handle_hdel(self, event_data, params, result);

    if (g_strcmp0(event_name, "incr") == 0)
        return handle_incr(self, event_data, params, result);

    if (g_strcmp0(event_name, "keys") == 0)
        return handle_keys(self, event_data, params, result);

    g_warning("redis: unknown handler '%s'", event_name);
    return FALSE;
}

static const gchar * const *
pod_redis_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return (const gchar * const *)handler_events;
}

/* --- Parameter introspection --- */

static const PodHandlerParamInfo *
pod_redis_module_get_handler_params(PodEventHandler  *self,
                                     const gchar      *handler_name,
                                     guint            *n_params)
{
	static const PodHandlerParamInfo subscribe_params[] = {
		{ "channels", "string", "Comma-separated channel names to subscribe to", TRUE }
	};
	static const PodHandlerParamInfo psubscribe_params[] = {
		{ "patterns", "string", "Comma-separated glob patterns to subscribe to", TRUE }
	};
	static const PodHandlerParamInfo publish_params[] = {
		{ "channel", "string", "Channel name to publish to", TRUE },
		{ "message", "string", "Message to publish (default empty)", FALSE }
	};
	static const PodHandlerParamInfo set_params[] = {
		{ "key", "string", "Key name", TRUE },
		{ "value", "string", "Value to set (default empty)", FALSE },
		{ "expire_seconds", "integer", "TTL in seconds (0 = no expiry)", FALSE }
	};
	/* Shared by: get, incr */
	static const PodHandlerParamInfo key_params[] = {
		{ "key", "string", "Key name", TRUE }
	};
	static const PodHandlerParamInfo del_params[] = {
		{ "keys", "string", "Comma-separated key names to delete", TRUE }
	};
	static const PodHandlerParamInfo expire_params[] = {
		{ "key", "string", "Key name", TRUE },
		{ "seconds", "integer", "TTL in seconds", TRUE }
	};
	/* Shared by: lpush, rpush */
	static const PodHandlerParamInfo list_push_params[] = {
		{ "key", "string", "List key name", TRUE },
		{ "value", "string", "Value to push (default empty)", FALSE }
	};
	static const PodHandlerParamInfo lrange_params[] = {
		{ "key", "string", "List key name", TRUE },
		{ "start", "integer", "Start index (default 0)", FALSE },
		{ "stop", "integer", "Stop index (default -1, meaning end)", FALSE }
	};
	static const PodHandlerParamInfo hset_params[] = {
		{ "key", "string", "Hash key name", TRUE },
		{ "field", "string", "Field name within the hash", TRUE },
		{ "value", "string", "Value to set (default empty)", FALSE }
	};
	/* Shared by: hget, hdel */
	static const PodHandlerParamInfo hget_params[] = {
		{ "key", "string", "Hash key name", TRUE },
		{ "field", "string", "Field name within the hash", TRUE }
	};
	static const PodHandlerParamInfo keys_params[] = {
		{ "pattern", "string", "Glob pattern to match keys (default '*')", FALSE }
	};

	(void)self;

	if (g_strcmp0(handler_name, "subscribe") == 0)
	{
		*n_params = G_N_ELEMENTS(subscribe_params);
		return subscribe_params;
	}
	else if (g_strcmp0(handler_name, "psubscribe") == 0)
	{
		*n_params = G_N_ELEMENTS(psubscribe_params);
		return psubscribe_params;
	}
	else if (g_strcmp0(handler_name, "publish") == 0)
	{
		*n_params = G_N_ELEMENTS(publish_params);
		return publish_params;
	}
	else if (g_strcmp0(handler_name, "set") == 0)
	{
		*n_params = G_N_ELEMENTS(set_params);
		return set_params;
	}
	else if (g_strcmp0(handler_name, "get") == 0 ||
	         g_strcmp0(handler_name, "incr") == 0)
	{
		*n_params = G_N_ELEMENTS(key_params);
		return key_params;
	}
	else if (g_strcmp0(handler_name, "del") == 0)
	{
		*n_params = G_N_ELEMENTS(del_params);
		return del_params;
	}
	else if (g_strcmp0(handler_name, "expire") == 0)
	{
		*n_params = G_N_ELEMENTS(expire_params);
		return expire_params;
	}
	else if (g_strcmp0(handler_name, "lpush") == 0 ||
	         g_strcmp0(handler_name, "rpush") == 0)
	{
		*n_params = G_N_ELEMENTS(list_push_params);
		return list_push_params;
	}
	else if (g_strcmp0(handler_name, "lrange") == 0)
	{
		*n_params = G_N_ELEMENTS(lrange_params);
		return lrange_params;
	}
	else if (g_strcmp0(handler_name, "hset") == 0)
	{
		*n_params = G_N_ELEMENTS(hset_params);
		return hset_params;
	}
	else if (g_strcmp0(handler_name, "hget") == 0 ||
	         g_strcmp0(handler_name, "hdel") == 0)
	{
		*n_params = G_N_ELEMENTS(hget_params);
		return hget_params;
	}
	else if (g_strcmp0(handler_name, "keys") == 0)
	{
		*n_params = G_N_ELEMENTS(keys_params);
		return keys_params;
	}

	*n_params = 0;
	return NULL;
}

/* --- Interface init --- */

void
pod_redis_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event           = pod_redis_module_handle_event;
    iface->get_supported_handlers = pod_redis_module_get_supported_handlers;
    iface->get_handler_params     = pod_redis_module_get_handler_params;
}
