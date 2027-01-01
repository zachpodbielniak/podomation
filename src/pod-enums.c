/*
 * pod-enums.c - Enumeration GType registration for libpodomation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */


#include "pod-enums.h"

/*
 * GType registration for PodEventKind.
 * Registers the enumeration values with the GLib type system for introspection.
 */
GType
pod_event_kind_get_type(void)
{
    static GType event_kind_type = 0;

    if (g_once_init_enter(&event_kind_type))
    {
        static const GEnumValue values[] = {
            { POD_EVENT_KIND_TIMER, "POD_EVENT_KIND_TIMER", "timer" },
            { POD_EVENT_KIND_CRON, "POD_EVENT_KIND_CRON", "cron" },
            { POD_EVENT_KIND_HTTP_REQUEST, "POD_EVENT_KIND_HTTP_REQUEST", "http-request" },
            { POD_EVENT_KIND_INOTIFY, "POD_EVENT_KIND_INOTIFY", "inotify" },
            { POD_EVENT_KIND_PROCESS_EXIT, "POD_EVENT_KIND_PROCESS_EXIT", "process-exit" },
            { POD_EVENT_KIND_PUBLIC_IP_CHANGE, "POD_EVENT_KIND_PUBLIC_IP_CHANGE", "public-ip-change" },
            { POD_EVENT_KIND_MESSAGE, "POD_EVENT_KIND_MESSAGE", "message" },
            { POD_EVENT_KIND_GPIO, "POD_EVENT_KIND_GPIO", "gpio" },
            { POD_EVENT_KIND_ENGINE_LIFECYCLE, "POD_EVENT_KIND_ENGINE_LIFECYCLE", "engine-lifecycle" },
            { POD_EVENT_KIND_DBUS, "POD_EVENT_KIND_DBUS", "dbus" },
            { POD_EVENT_KIND_JOURNAL, "POD_EVENT_KIND_JOURNAL", "journal" },
            { POD_EVENT_KIND_STREAM, "POD_EVENT_KIND_STREAM", "stream" },
            { POD_EVENT_KIND_SOCKET, "POD_EVENT_KIND_SOCKET", "socket" },
            { POD_EVENT_KIND_CERT_EXPIRY, "POD_EVENT_KIND_CERT_EXPIRY", "cert-expiry" },
            { POD_EVENT_KIND_DNS_CHANGE, "POD_EVENT_KIND_DNS_CHANGE", "dns-change" },
            { POD_EVENT_KIND_CONTAINER, "POD_EVENT_KIND_CONTAINER", "container" },
            { POD_EVENT_KIND_CHAT, "POD_EVENT_KIND_CHAT", "chat" },
            { POD_EVENT_KIND_HEALTH_STATE, "POD_EVENT_KIND_HEALTH_STATE", "health-state" },
            { POD_EVENT_KIND_DATABASE, "POD_EVENT_KIND_DATABASE", "database" },
            { POD_EVENT_KIND_UDEV, "POD_EVENT_KIND_UDEV", "udev" },
            { POD_EVENT_KIND_MOUNT, "POD_EVENT_KIND_MOUNT", "mount" },
            { POD_EVENT_KIND_FILESYSTEM, "POD_EVENT_KIND_FILESYSTEM", "filesystem" },
            { POD_EVENT_KIND_VM, "POD_EVENT_KIND_VM", "vm" },
            { POD_EVENT_KIND_CUSTOM, "POD_EVENT_KIND_CUSTOM", "custom" },
            { POD_EVENT_KIND_POWER, "POD_EVENT_KIND_POWER", "power" },
            { POD_EVENT_KIND_WIFI, "POD_EVENT_KIND_WIFI", "wifi" },
            { POD_EVENT_KIND_ETHERNET, "POD_EVENT_KIND_ETHERNET", "ethernet" },
            { POD_EVENT_KIND_IDLE, "POD_EVENT_KIND_IDLE", "idle" },
            { POD_EVENT_KIND_BLUETOOTH, "POD_EVENT_KIND_BLUETOOTH", "bluetooth" },
            { POD_EVENT_KIND_MPRIS, "POD_EVENT_KIND_MPRIS", "mpris" },
            { POD_EVENT_KIND_DISPLAY, "POD_EVENT_KIND_DISPLAY", "display" },
            { POD_EVENT_KIND_NOTIFICATION, "POD_EVENT_KIND_NOTIFICATION", "notification" },
            { POD_EVENT_KIND_AUDIO, "POD_EVENT_KIND_AUDIO", "audio" },
            { POD_EVENT_KIND_CLIPBOARD, "POD_EVENT_KIND_CLIPBOARD", "clipboard" },
            { POD_EVENT_KIND_CAMERA, "POD_EVENT_KIND_CAMERA", "camera" },
            { POD_EVENT_KIND_GEO, "POD_EVENT_KIND_GEO", "geo" },
            { POD_EVENT_KIND_WEATHER, "POD_EVENT_KIND_WEATHER", "weather" },
            { POD_EVENT_KIND_MARKET, "POD_EVENT_KIND_MARKET", "market" },
            { POD_EVENT_KIND_SYSTEMD, "POD_EVENT_KIND_SYSTEMD", "systemd" },
            { POD_EVENT_KIND_SYSMON, "POD_EVENT_KIND_SYSMON", "sysmon" },
            { POD_EVENT_KIND_REGISTRY, "POD_EVENT_KIND_REGISTRY", "registry" },
            { POD_EVENT_KIND_DISK, "POD_EVENT_KIND_DISK", "disk" },
            { POD_EVENT_KIND_AUTH, "POD_EVENT_KIND_AUTH", "auth" },
            { POD_EVENT_KIND_OCTOPRINT, "POD_EVENT_KIND_OCTOPRINT", "octoprint" },
            { POD_EVENT_KIND_TELEGRAM, "POD_EVENT_KIND_TELEGRAM", "telegram" },
            { POD_EVENT_KIND_CONTEXT, "POD_EVENT_KIND_CONTEXT", "context" },
            { POD_EVENT_KIND_CMACS, "POD_EVENT_KIND_CMACS", "cmacs" },
            { POD_EVENT_KIND_RECEIPT, "POD_EVENT_KIND_RECEIPT", "receipt" },
            { 0, NULL, NULL }
        };

        GType type = g_enum_register_static("PodEventKind", values);
        g_once_init_leave(&event_kind_type, type);
    }

    return event_kind_type;
}

/*
 * GType registration for PodModuleRole.
 * Registers the enumeration values with the GLib type system for introspection.
 */
GType
pod_module_role_get_type(void)
{
    static GType module_role_type = 0;

    if (g_once_init_enter(&module_role_type))
    {
        static const GEnumValue values[] = {
            { POD_MODULE_ROLE_EVENT_SOURCE, "POD_MODULE_ROLE_EVENT_SOURCE", "event-source" },
            { POD_MODULE_ROLE_EVENT_HANDLER, "POD_MODULE_ROLE_EVENT_HANDLER", "event-handler" },
            { POD_MODULE_ROLE_DUAL, "POD_MODULE_ROLE_DUAL", "dual" },
            { 0, NULL, NULL }
        };

        GType type = g_enum_register_static("PodModuleRole", values);
        g_once_init_leave(&module_role_type, type);
    }

    return module_role_type;
}

/*
 * GType registration for PodEngineState.
 * Registers the enumeration values with the GLib type system for introspection.
 */
GType
pod_engine_state_get_type(void)
{
    static GType engine_state_type = 0;

    if (g_once_init_enter(&engine_state_type))
    {
        static const GEnumValue values[] = {
            { POD_ENGINE_STATE_IDLE, "POD_ENGINE_STATE_IDLE", "idle" },
            { POD_ENGINE_STATE_RUNNING, "POD_ENGINE_STATE_RUNNING", "running" },
            { POD_ENGINE_STATE_SHUTTING_DOWN, "POD_ENGINE_STATE_SHUTTING_DOWN", "shutting-down" },
            { POD_ENGINE_STATE_STOPPED, "POD_ENGINE_STATE_STOPPED", "stopped" },
            { 0, NULL, NULL }
        };

        GType type = g_enum_register_static("PodEngineState", values);
        g_once_init_leave(&engine_state_type, type);
    }

    return engine_state_type;
}

/*
 * GType registration for PodPodHealth.
 * Registers the enumeration values with the GLib type system for introspection.
 */
GType
pod_pod_health_get_type(void)
{
    static GType pod_health_type = 0;

    if (g_once_init_enter(&pod_health_type))
    {
        static const GEnumValue values[] = {
            { POD_POD_HEALTH_HEALTHY, "POD_POD_HEALTH_HEALTHY", "healthy" },
            { POD_POD_HEALTH_DEGRADED, "POD_POD_HEALTH_DEGRADED", "degraded" },
            { POD_POD_HEALTH_FAILED, "POD_POD_HEALTH_FAILED", "failed" },
            { POD_POD_HEALTH_RECOVERING, "POD_POD_HEALTH_RECOVERING", "recovering" },
            { 0, NULL, NULL }
        };

        GType type = g_enum_register_static("PodPodHealth", values);
        g_once_init_leave(&pod_health_type, type);
    }

    return pod_health_type;
}

/*
 * GType registration for PodFilterOutcome.
 * Registers the enumeration values with the GLib type system for introspection.
 */
GType
pod_filter_outcome_get_type(void)
{
    static GType filter_outcome_type = 0;

    if (g_once_init_enter(&filter_outcome_type))
    {
        static const GEnumValue values[] = {
            { POD_FILTER_RAN, "POD_FILTER_RAN", "ran" },
            { POD_FILTER_FAILED, "POD_FILTER_FAILED", "failed" },
            { POD_FILTER_SKIPPED, "POD_FILTER_SKIPPED", "skipped" },
            { POD_FILTER_ABORTED, "POD_FILTER_ABORTED", "aborted" },
            { 0, NULL, NULL }
        };

        GType type = g_enum_register_static("PodFilterOutcome", values);
        g_once_init_leave(&filter_outcome_type, type);
    }

    return filter_outcome_type;
}

/*
 * GType registration for PodLogLevel.
 * Registers the enumeration values with the GLib type system for introspection.
 */
GType
pod_log_level_get_type(void)
{
    static GType log_level_type = 0;

    if (g_once_init_enter(&log_level_type))
    {
        static const GEnumValue values[] = {
            { POD_LOG_LEVEL_DEBUG, "POD_LOG_LEVEL_DEBUG", "debug" },
            { POD_LOG_LEVEL_INFO, "POD_LOG_LEVEL_INFO", "info" },
            { POD_LOG_LEVEL_WARNING, "POD_LOG_LEVEL_WARNING", "warning" },
            { POD_LOG_LEVEL_ERROR, "POD_LOG_LEVEL_ERROR", "error" },
            { 0, NULL, NULL }
        };

        GType type = g_enum_register_static("PodLogLevel", values);
        g_once_init_leave(&log_level_type, type);
    }

    return log_level_type;
}
