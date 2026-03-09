/*
 * pod-serial-private.h - Private internals for serial module
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "pod-serial-module.h"

struct _PodSerialModule
{
    PodModule parent_instance;

    /* Connection config */
    gchar    *device;           /* e.g. "/dev/ttyUSB0" */
    guint     baud_rate;        /* e.g. 9600 */
    guint     data_bits;        /* 5, 6, 7, or 8 */
    guint     stop_bits;        /* 1 or 2 */
    gchar    *parity;           /* "none", "even", "odd" */
    gboolean  line_mode;        /* emit per line vs per read() */
    guint     read_timeout_ms;  /* poll timeout */

    /* File descriptor */
    gint      fd;               /* -1 = closed */

    /* Background read thread */
    GThread  *read_thread;
    gboolean  running;

    /* Thread-safe fd access */
    GMutex    fd_mutex;

    /* Main loop integration */
    GMainContext *main_context;

    /* Line accumulation buffer (line_mode only) */
    GString  *line_buffer;
};

/* Interface inits (defined in source/handler .c files) */
void pod_serial_module_event_source_init (PodEventSourceInterface  *iface);
void pod_serial_module_event_handler_init(PodEventHandlerInterface *iface);
