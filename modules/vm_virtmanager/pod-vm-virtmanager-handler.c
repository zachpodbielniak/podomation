/*
 * pod-vm-virtmanager-handler.c - libvirt PodEventHandler implementation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Handles VM management operations via the libvirt C API: start, shutdown,
 * destroy, reboot, reset, suspend, resume, save, restore, snapshot
 * management, migration, resource adjustment, device attach/detach,
 * domain listing, info queries, and XML define.
 */

#include <podomation.h>

#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <libvirt/libvirt.h>
#include <libvirt/virterror.h>

#include "pod-vm-virtmanager-private.h"

/*
 * The one list of what this module can do.
 *
 * It carries the one-line summary as well as the name, because the help
 * text is built from it -- `help-module vm_virtmanager` used to state a
 * count and a list written out by hand beside this table, and the two
 * had drifted apart: it said "22 VM management operations" over a list
 * of 24, with `undefine` missing from both. `undefine` is what lets a
 * caller clean up a domain it defined, so somebody looking for it read
 * the help and concluded the module could not.
 */
typedef struct
{
    const gchar *name;
    const gchar *summary;
} VmHandlerInfo;

static const VmHandlerInfo vm_handlers[] = {
    { "start",             "Start a defined (shutoff) domain"            },
    { "shutdown",          "Graceful shutdown"                           },
    { "destroy",           "Force stop (like pulling the plug)"          },
    { "reboot",            "Reboot the domain"                           },
    { "reset",             "Hard reset (no clean shutdown)"              },
    { "suspend",           "Pause the domain"                            },
    { "resume",            "Resume a paused domain"                      },
    { "save",              "Save domain state to file"                   },
    { "restore",           "Restore domain state from file"              },
    { "create_snapshot",   "Create a domain snapshot"                    },
    { "delete_snapshot",   "Delete a domain snapshot"                    },
    { "revert_snapshot",   "Revert to a snapshot"                        },
    { "list_snapshots",    "List snapshots for a domain"                 },
    { "migrate",           "Live migrate domain to another host"         },
    { "get_info",          "Get domain information"                      },
    { "get_xml",           "Get domain XML description"                  },
    { "set_vcpus",         "Set number of virtual CPUs"                  },
    { "set_memory",        "Set memory allocation"                       },
    { "attach_device",     "Hot-attach a device via XML"                 },
    { "detach_device",     "Hot-detach a device via XML"                 },
    { "attach_filesystem", "Share a host directory (virtiofs/9p)"        },
    { "detach_filesystem", "Remove a shared host directory"              },
    { "list_domains",      "List all domains"                            },
    { "define_xml",        "Define a domain from XML"                    },
    { "undefine",          "Remove a shutoff domain's definition"        }
};

/*
 * The same table as a NULL-terminated name array, which is the shape
 * PodEventHandler asks for.
 */
static const gchar *const *
vm_handler_names(void)
{
    static const gchar *names[G_N_ELEMENTS(vm_handlers) + 1];
    static gsize built = 0;

    if (g_once_init_enter(&built))
    {
        gsize i;

        for (i = 0; i < G_N_ELEMENTS(vm_handlers); i++)
            names[i] = vm_handlers[i].name;

        names[G_N_ELEMENTS(vm_handlers)] = NULL;
        g_once_init_leave(&built, 1);
    }

    return (const gchar *const *)names;
}

/* --- Parameter info arrays for each handler --- */

static const PodHandlerParamInfo start_params[] = {
    { "domain", "string", "Domain name or UUID to start", TRUE }
};

static const PodHandlerParamInfo shutdown_params[] = {
    { "domain", "string", "Domain name or UUID to shut down", TRUE },
    { "mode",   "string", "Shutdown mode: \"acpi\" or \"agent\" (default: acpi)", FALSE }
};

static const PodHandlerParamInfo destroy_params[] = {
    { "domain", "string", "Domain name or UUID to force stop", TRUE }
};

static const PodHandlerParamInfo reboot_params[] = {
    { "domain", "string", "Domain name or UUID to reboot", TRUE }
};

static const PodHandlerParamInfo reset_params[] = {
    { "domain", "string", "Domain name or UUID to hard reset", TRUE }
};

static const PodHandlerParamInfo suspend_params[] = {
    { "domain", "string", "Domain name or UUID to suspend", TRUE }
};

static const PodHandlerParamInfo resume_params[] = {
    { "domain", "string", "Domain name or UUID to resume", TRUE }
};

static const PodHandlerParamInfo save_params[] = {
    { "domain", "string", "Domain name or UUID to save", TRUE },
    { "path",   "string", "File path to save the domain state to", TRUE }
};

static const PodHandlerParamInfo restore_params[] = {
    { "path", "string", "File path to restore the domain state from", TRUE }
};

static const PodHandlerParamInfo create_snapshot_params[] = {
    { "domain",         "string",  "Domain name or UUID",                  TRUE },
    { "name",           "string",  "Snapshot name",                         TRUE },
    { "description",    "string",  "Snapshot description",                  FALSE },
    { "include_memory", "boolean", "true: disks and memory; false: disks only (external on a running domain); unset: libvirt's internal snapshot", FALSE }
};

static const PodHandlerParamInfo delete_snapshot_params[] = {
    { "domain",          "string",  "Domain name or UUID",                  TRUE },
    { "name",            "string",  "Snapshot name to delete",              TRUE },
    { "delete_children", "boolean", "Also delete child snapshots",          FALSE }
};

static const PodHandlerParamInfo revert_snapshot_params[] = {
    { "domain", "string",  "Domain name or UUID",                          TRUE },
    { "name",   "string",  "Snapshot name to revert to",                   TRUE },
    { "force",  "boolean", "Force revert even if domain is running",       FALSE }
};

static const PodHandlerParamInfo list_snapshots_params[] = {
    { "domain", "string", "Domain name or UUID", TRUE }
};

static const PodHandlerParamInfo migrate_params[] = {
    { "domain",        "string", "Domain name or UUID to migrate",          TRUE },
    { "dest_uri",      "string", "Destination libvirt URI",                 TRUE },
    { "bandwidth_mbps","uint32", "Migration bandwidth limit in Mbps",       FALSE }
};

static const PodHandlerParamInfo get_info_params[] = {
    { "domain", "string", "Domain name or UUID", TRUE }
};

static const PodHandlerParamInfo get_xml_params[] = {
    { "domain",   "string",  "Domain name or UUID",                        TRUE },
    { "inactive", "boolean", "Get inactive (persistent) XML definition",   FALSE }
};

static const PodHandlerParamInfo set_vcpus_params[] = {
    { "domain", "string",  "Domain name or UUID",                          TRUE },
    { "count",  "uint32",  "Number of virtual CPUs",                       TRUE },
    { "live",   "boolean", "Apply to running domain",                      FALSE },
    { "config", "boolean", "Apply to persistent configuration",            FALSE }
};

static const PodHandlerParamInfo set_memory_params[] = {
    { "domain",    "string",  "Domain name or UUID",                       TRUE },
    { "memory_kb", "uint32",  "Memory size in kilobytes",                  TRUE },
    { "live",      "boolean", "Apply to running domain",                   FALSE },
    { "config",    "boolean", "Apply to persistent configuration",         FALSE }
};

static const PodHandlerParamInfo attach_device_params[] = {
    { "domain", "string", "Domain name or UUID",                           TRUE },
    { "xml",    "string", "Device XML to attach",                          TRUE }
};

static const PodHandlerParamInfo detach_device_params[] = {
    { "domain", "string", "Domain name or UUID",                           TRUE },
    { "xml",    "string", "Device XML to detach",                          TRUE }
};

static const PodHandlerParamInfo attach_filesystem_params[] = {
    { "domain",    "string",  "Domain name or UUID",                        TRUE  },
    { "source",    "string",  "Host directory to share",                    TRUE  },
    { "target",    "string",  "Mount tag the guest mounts by",              TRUE  },
    { "driver",    "string",  "\"virtiofs\" (default) or \"9p\"",             FALSE },
    { "read_only", "boolean", "Share read-only (default false)",            FALSE },
    { "live",      "boolean", "Apply to the running domain (default true)", FALSE },
    { "config",    "boolean", "Persist in the domain config (default true)",FALSE }
};

static const PodHandlerParamInfo detach_filesystem_params[] = {
    { "domain", "string",  "Domain name or UUID",                           TRUE  },
    { "target", "string",  "Mount tag to remove",                           TRUE  },
    { "driver", "string",  "\"virtiofs\" (default) or \"9p\"",                FALSE },
    { "live",   "boolean", "Apply to the running domain (default true)",    FALSE },
    { "config", "boolean", "Persist in the domain config (default true)",   FALSE }
};

static const PodHandlerParamInfo list_domains_params[] = {
    { "state", "string", "Filter: \"running\", \"inactive\", or \"all\" (default: all)", FALSE }
};

static const PodHandlerParamInfo define_xml_params[] = {
    { "xml", "string", "Domain XML to define", TRUE }
};

static const PodHandlerParamInfo undefine_params[] = {
    { "domain",   "string",  "Domain name or UUID to undefine", TRUE },
    { "storage",  "boolean", "Also delete managed save state and snapshot "
                             "metadata (default: TRUE)", FALSE }
};

/* --- Return field info arrays --- */

static const PodHandlerReturnInfo success_error_return[] = {
    { "success", "boolean", "Whether the operation succeeded" },
    { "error",   "string",  "Error message on failure" }
};

static const PodHandlerReturnInfo list_snapshots_return[] = {
    { "snapshots", "string", "JSON array of snapshot names" },
    { "count",     "uint32", "Number of snapshots" }
};

static const PodHandlerReturnInfo get_info_return[] = {
    { "state",         "string",  "Domain state (running, paused, shutoff, etc.)" },
    { "max_memory_kb", "string",  "Maximum memory in kilobytes" },
    { "memory_kb",     "string",  "Current memory in kilobytes" },
    { "nr_virt_cpus",  "uint32",  "Number of virtual CPUs" },
    { "cpu_time_ns",   "string",  "CPU time used in nanoseconds" },
    { "autostart",     "boolean", "Whether the domain is set to autostart" },
    { "persistent",    "boolean", "Whether the domain is persistent" }
};

static const PodHandlerReturnInfo get_xml_return[] = {
    { "xml", "string", "Domain XML description" }
};

static const PodHandlerReturnInfo list_domains_return[] = {
    { "domains", "string", "JSON array of domain info objects" },
    { "count",   "uint32", "Number of domains" }
};

static const PodHandlerReturnInfo define_xml_return[] = {
    { "success",     "boolean", "Whether the domain was defined" },
    { "domain_name", "string",  "Name of the defined domain" },
    { "error",       "string",  "Error message on failure" }
};

/* --- Helper: extract string param from variant --- */

/*
 * A handler's arguments arrive as a positional tuple from the DSL --
 * both call forms build one -- and as an a{sv} from a C caller. These
 * read only the a{sv}, so every virt-manager handler written in DSL was
 * refused for a domain that had been supplied, and the refusal names
 * the argument rather than the marshalling.
 *
 * pod_params_lookup_* reads both and takes the position from this
 * module's own get_handler_params(), so a parameter cannot be added to
 * one marshalling and not the other.
 */
static const gchar *
get_string_param(PodVmVirtmanagerModule *self,
                 const gchar            *event_name,
                 GVariant               *params,
                 const gchar            *key)
{
    return pod_params_lookup_string(POD_EVENT_HANDLER(self), event_name,
                                    params, key);
}

static gboolean
get_bool_param(PodVmVirtmanagerModule *self,
               const gchar            *event_name,
               GVariant               *params,
               const gchar            *key,
               gboolean                default_val)
{
    return pod_params_lookup_boolean(POD_EVENT_HANDLER(self), event_name,
                                     params, key, default_val);
}

static guint32
get_uint32_param(PodVmVirtmanagerModule *self,
                 const gchar            *event_name,
                 GVariant               *params,
                 const gchar            *key,
                 guint32                 default_val)
{
    return (guint32)pod_params_lookup_int64(POD_EVENT_HANDLER(self),
                                            event_name, params, key,
                                            (gint64)default_val);
}

/* --- Helper: look up domain by name or UUID --- */

static virDomainPtr
lookup_domain(virConnectPtr conn, const gchar *identifier)
{
    virDomainPtr dom;

    dom = virDomainLookupByName(conn, identifier);
    if (dom == NULL)
        dom = virDomainLookupByUUIDString(conn, identifier);
    return dom;
}

/* --- Helper: get last libvirt error message --- */

static const gchar *
last_vir_error(void)
{
    virErrorPtr err;

    err = virGetLastError();
    if (err != NULL && err->message != NULL)
        return err->message;
    return "unknown libvirt error";
}

/* --- Helper: build success/error result --- */

static void
build_success_result(GVariant **result)
{
    GVariantBuilder rb;

    if (result == NULL)
        return;

    g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&rb, "{sv}", "success",
                          g_variant_new_boolean(TRUE));
    g_variant_builder_add(&rb, "{sv}", "error",
                          g_variant_new_string(""));
    *result = g_variant_builder_end(&rb);
}

static void
build_error_result(GVariant   **result,
                   const gchar *msg)
{
    GVariantBuilder rb;

    if (result == NULL)
        return;

    g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(&rb, "{sv}", "success",
                          g_variant_new_boolean(FALSE));
    g_variant_builder_add(&rb, "{sv}", "error",
                          pod_variant_new_string_lossy(msg != NULL ? msg : ""));
    *result = g_variant_builder_end(&rb);
}

/* --- Domain state to string --- */

static const gchar *
domain_state_str(int state)
{
    switch (state)
    {
    case VIR_DOMAIN_NOSTATE:     return "nostate";
    case VIR_DOMAIN_RUNNING:     return "running";
    case VIR_DOMAIN_BLOCKED:     return "blocked";
    case VIR_DOMAIN_PAUSED:      return "paused";
    case VIR_DOMAIN_SHUTDOWN:    return "shutdown";
    case VIR_DOMAIN_SHUTOFF:     return "shutoff";
    case VIR_DOMAIN_CRASHED:     return "crashed";
    case VIR_DOMAIN_PMSUSPENDED: return "pmsuspended";
    default:                     return "unknown";
    }
}

/* ================================================================
 * Handler implementations
 * ================================================================ */

static gboolean
handle_start(PodVmVirtmanagerModule *self,
             const gchar            *event_name,
             GVariant               *params,
             GVariant              **result)
{
    const gchar  *domain_id;
    virDomainPtr  dom;

    domain_id = get_string_param(self, event_name, params, "domain");
    if (domain_id == NULL)
    {
        build_error_result(result, "missing required parameter: domain");
        return FALSE;
    }

    dom = lookup_domain(self->conn, domain_id);
    if (dom == NULL)
    {
        build_error_result(result, last_vir_error());
        return FALSE;
    }

    if (virDomainCreate(dom) < 0)
    {
        build_error_result(result, last_vir_error());
        virDomainFree(dom);
        return FALSE;
    }

    build_success_result(result);
    virDomainFree(dom);
    return TRUE;
}

static gboolean
handle_shutdown(PodVmVirtmanagerModule *self,
                const gchar            *event_name,
                GVariant               *params,
                GVariant              **result)
{
    const gchar  *domain_id;
    const gchar  *mode;
    virDomainPtr  dom;
    guint         flags;
    gint          ret;

    domain_id = get_string_param(self, event_name, params, "domain");
    if (domain_id == NULL)
    {
        build_error_result(result, "missing required parameter: domain");
        return FALSE;
    }

    dom = lookup_domain(self->conn, domain_id);
    if (dom == NULL)
    {
        build_error_result(result, last_vir_error());
        return FALSE;
    }

    mode = get_string_param(self, event_name, params, "mode");
    flags = 0;
    if (mode != NULL)
    {
        if (g_strcmp0(mode, "agent") == 0)
            flags = VIR_DOMAIN_SHUTDOWN_GUEST_AGENT;
        else if (g_strcmp0(mode, "acpi") == 0)
            flags = VIR_DOMAIN_SHUTDOWN_ACPI_POWER_BTN;
    }

    ret = virDomainShutdownFlags(dom, flags);
    if (ret < 0)
    {
        build_error_result(result, last_vir_error());
        virDomainFree(dom);
        return FALSE;
    }

    build_success_result(result);
    virDomainFree(dom);
    return TRUE;
}

static gboolean
handle_destroy(PodVmVirtmanagerModule *self,
               const gchar            *event_name,
               GVariant               *params,
               GVariant              **result)
{
    const gchar  *domain_id;
    virDomainPtr  dom;

    domain_id = get_string_param(self, event_name, params, "domain");
    if (domain_id == NULL)
    {
        build_error_result(result, "missing required parameter: domain");
        return FALSE;
    }

    dom = lookup_domain(self->conn, domain_id);
    if (dom == NULL)
    {
        build_error_result(result, last_vir_error());
        return FALSE;
    }

    if (virDomainDestroy(dom) < 0)
    {
        build_error_result(result, last_vir_error());
        virDomainFree(dom);
        return FALSE;
    }

    build_success_result(result);
    virDomainFree(dom);
    return TRUE;
}

static gboolean
handle_reboot(PodVmVirtmanagerModule *self,
              const gchar            *event_name,
              GVariant               *params,
              GVariant              **result)
{
    const gchar  *domain_id;
    virDomainPtr  dom;

    domain_id = get_string_param(self, event_name, params, "domain");
    if (domain_id == NULL)
    {
        build_error_result(result, "missing required parameter: domain");
        return FALSE;
    }

    dom = lookup_domain(self->conn, domain_id);
    if (dom == NULL)
    {
        build_error_result(result, last_vir_error());
        return FALSE;
    }

    if (virDomainReboot(dom, 0) < 0)
    {
        build_error_result(result, last_vir_error());
        virDomainFree(dom);
        return FALSE;
    }

    build_success_result(result);
    virDomainFree(dom);
    return TRUE;
}

static gboolean
handle_reset(PodVmVirtmanagerModule *self,
             const gchar            *event_name,
             GVariant               *params,
             GVariant              **result)
{
    const gchar  *domain_id;
    virDomainPtr  dom;

    domain_id = get_string_param(self, event_name, params, "domain");
    if (domain_id == NULL)
    {
        build_error_result(result, "missing required parameter: domain");
        return FALSE;
    }

    dom = lookup_domain(self->conn, domain_id);
    if (dom == NULL)
    {
        build_error_result(result, last_vir_error());
        return FALSE;
    }

    if (virDomainReset(dom, 0) < 0)
    {
        build_error_result(result, last_vir_error());
        virDomainFree(dom);
        return FALSE;
    }

    build_success_result(result);
    virDomainFree(dom);
    return TRUE;
}

static gboolean
handle_suspend(PodVmVirtmanagerModule *self,
               const gchar            *event_name,
               GVariant               *params,
               GVariant              **result)
{
    const gchar  *domain_id;
    virDomainPtr  dom;

    domain_id = get_string_param(self, event_name, params, "domain");
    if (domain_id == NULL)
    {
        build_error_result(result, "missing required parameter: domain");
        return FALSE;
    }

    dom = lookup_domain(self->conn, domain_id);
    if (dom == NULL)
    {
        build_error_result(result, last_vir_error());
        return FALSE;
    }

    if (virDomainSuspend(dom) < 0)
    {
        build_error_result(result, last_vir_error());
        virDomainFree(dom);
        return FALSE;
    }

    build_success_result(result);
    virDomainFree(dom);
    return TRUE;
}

static gboolean
handle_resume(PodVmVirtmanagerModule *self,
              const gchar            *event_name,
              GVariant               *params,
              GVariant              **result)
{
    const gchar  *domain_id;
    virDomainPtr  dom;

    domain_id = get_string_param(self, event_name, params, "domain");
    if (domain_id == NULL)
    {
        build_error_result(result, "missing required parameter: domain");
        return FALSE;
    }

    dom = lookup_domain(self->conn, domain_id);
    if (dom == NULL)
    {
        build_error_result(result, last_vir_error());
        return FALSE;
    }

    if (virDomainResume(dom) < 0)
    {
        build_error_result(result, last_vir_error());
        virDomainFree(dom);
        return FALSE;
    }

    build_success_result(result);
    virDomainFree(dom);
    return TRUE;
}

static gboolean
handle_save(PodVmVirtmanagerModule *self,
            const gchar            *event_name,
            GVariant               *params,
            GVariant              **result)
{
    const gchar  *domain_id;
    const gchar  *path;
    virDomainPtr  dom;

    domain_id = get_string_param(self, event_name, params, "domain");
    path      = get_string_param(self, event_name, params, "path");
    if (domain_id == NULL || path == NULL)
    {
        build_error_result(result,
            "missing required parameter: domain and path");
        return FALSE;
    }

    dom = lookup_domain(self->conn, domain_id);
    if (dom == NULL)
    {
        build_error_result(result, last_vir_error());
        return FALSE;
    }

    if (virDomainSave(dom, path) < 0)
    {
        build_error_result(result, last_vir_error());
        virDomainFree(dom);
        return FALSE;
    }

    build_success_result(result);
    virDomainFree(dom);
    return TRUE;
}

static gboolean
handle_restore(PodVmVirtmanagerModule *self,
               const gchar            *event_name,
               GVariant               *params,
               GVariant              **result)
{
    const gchar *path;

    path = get_string_param(self, event_name, params, "path");
    if (path == NULL)
    {
        build_error_result(result, "missing required parameter: path");
        return FALSE;
    }

    if (virDomainRestore(self->conn, path) < 0)
    {
        build_error_result(result, last_vir_error());
        return FALSE;
    }

    build_success_result(result);
    return TRUE;
}

/*
 * build_snapshot_xml:
 * @name: the snapshot name
 * @description: (nullable): its description
 *
 * The <domainsnapshot> document for create_snapshot. Both values are
 * handler parameters, so they can carry event data, and they were
 * printf'd in raw: a name of
 * `x</name><memory snapshot='external' file='/home/u/.bashrc'/><name>y`
 * added elements, pointing libvirt's memory or disk output at a path the
 * hypervisor's user could write, which it then overwrote (VENTURE #894).
 * Escaped as build_filesystem_xml() always did.
 *
 * Returns: (transfer full): the XML
 */
static gchar *
build_snapshot_xml(const gchar *name,
                   const gchar *description)
{
    g_autofree gchar *name_esc = g_markup_escape_text(name, -1);
    g_autofree gchar *desc_esc = NULL;

    if (description == NULL)
        return g_strdup_printf(
            "<domainsnapshot><name>%s</name></domainsnapshot>", name_esc);

    desc_esc = g_markup_escape_text(description, -1);

    return g_strdup_printf(
        "<domainsnapshot><name>%s</name>"
        "<description>%s</description></domainsnapshot>",
        name_esc, desc_esc);
}

/*
 * snapshot_create_flags:
 * @include_memory: 1 or 0 when the caller said, -1 when it did not
 * @running: whether the domain is running
 *
 * The flags for virDomainSnapshotCreateXML(). The default used to be
 * VIR_DOMAIN_SNAPSHOT_CREATE_DISK_ONLY, which on a running domain is an
 * *external* snapshot: libvirt writes a new overlay file beside each
 * disk and switches the live and persistent definition onto it. A
 * caller taking one per boot (clawtilla's snapshot_on_start) grew the
 * backing chain by a file per session, and nothing removed them
 * (VENTURE #893).
 *
 * Unless the caller says otherwise the snapshot is now libvirt's
 * default, internal one (flags 0): inside the qcow2, no new file. For a
 * shut-off domain that is a disk snapshot; for a running one it is a
 * full checkpoint, disks and memory. An explicit include_memory of
 * false on a running domain still asks for disk-only, and libvirt can
 * only do that externally, so it still adds an overlay -- the caller
 * asked for it by name.
 *
 * Returns: the flags
 */
static guint
snapshot_create_flags(gint     include_memory,
                      gboolean running)
{
    if (include_memory == 0 && running)
        return VIR_DOMAIN_SNAPSHOT_CREATE_DISK_ONLY;

    return 0;
}

static gboolean
handle_create_snapshot(PodVmVirtmanagerModule *self,
                       const gchar            *event_name,
                       GVariant               *params,
                       GVariant              **result)
{
    const gchar            *domain_id;
    const gchar            *name;
    const gchar            *description;
    gint                    include_memory;
    virDomainPtr            dom;
    virDomainSnapshotPtr    snap;
    gchar                  *xml;
    guint                   flags;

    domain_id = get_string_param(self, event_name, params, "domain");
    name      = get_string_param(self, event_name, params, "name");
    if (domain_id == NULL || name == NULL)
    {
        build_error_result(result,
            "missing required parameter: domain and name");
        return FALSE;
    }

    dom = lookup_domain(self->conn, domain_id);
    if (dom == NULL)
    {
        build_error_result(result, last_vir_error());
        return FALSE;
    }

    description = get_string_param(self, event_name, params, "description");

    /*
     * Absent and false differ here (see snapshot_create_flags()), and an
     * absent parameter answers with whichever default it is given.
     */
    if (get_bool_param(self, event_name, params, "include_memory", TRUE) !=
        get_bool_param(self, event_name, params, "include_memory", FALSE))
        include_memory = -1;
    else
        include_memory = get_bool_param(self, event_name, params,
                                        "include_memory", FALSE) ? 1 : 0;

    xml   = build_snapshot_xml(name, description);
    flags = snapshot_create_flags(include_memory,
                                  virDomainIsActive(dom) == 1);

    snap = virDomainSnapshotCreateXML(dom, xml, flags);
    g_free(xml);

    if (snap == NULL)
    {
        build_error_result(result, last_vir_error());
        virDomainFree(dom);
        return FALSE;
    }

    virDomainSnapshotFree(snap);
    build_success_result(result);
    virDomainFree(dom);
    return TRUE;
}

static gboolean
handle_delete_snapshot(PodVmVirtmanagerModule *self,
                       const gchar            *event_name,
                       GVariant               *params,
                       GVariant              **result)
{
    const gchar            *domain_id;
    const gchar            *name;
    gboolean                delete_children;
    virDomainPtr            dom;
    virDomainSnapshotPtr    snap;
    guint                   flags;

    domain_id = get_string_param(self, event_name, params, "domain");
    name      = get_string_param(self, event_name, params, "name");
    if (domain_id == NULL || name == NULL)
    {
        build_error_result(result,
            "missing required parameter: domain and name");
        return FALSE;
    }

    dom = lookup_domain(self->conn, domain_id);
    if (dom == NULL)
    {
        build_error_result(result, last_vir_error());
        return FALSE;
    }

    snap = virDomainSnapshotLookupByName(dom, name, 0);
    if (snap == NULL)
    {
        build_error_result(result, last_vir_error());
        virDomainFree(dom);
        return FALSE;
    }

    delete_children = get_bool_param(self, event_name, params,
                                     "delete_children", FALSE);
    flags = 0;
    if (delete_children)
        flags |= VIR_DOMAIN_SNAPSHOT_DELETE_CHILDREN;

    if (virDomainSnapshotDelete(snap, flags) < 0)
    {
        build_error_result(result, last_vir_error());
        virDomainSnapshotFree(snap);
        virDomainFree(dom);
        return FALSE;
    }

    virDomainSnapshotFree(snap);
    build_success_result(result);
    virDomainFree(dom);
    return TRUE;
}

static gboolean
handle_revert_snapshot(PodVmVirtmanagerModule *self,
                       const gchar            *event_name,
                       GVariant               *params,
                       GVariant              **result)
{
    const gchar            *domain_id;
    const gchar            *name;
    gboolean                force;
    virDomainPtr            dom;
    virDomainSnapshotPtr    snap;
    guint                   flags;

    domain_id = get_string_param(self, event_name, params, "domain");
    name      = get_string_param(self, event_name, params, "name");
    if (domain_id == NULL || name == NULL)
    {
        build_error_result(result,
            "missing required parameter: domain and name");
        return FALSE;
    }

    dom = lookup_domain(self->conn, domain_id);
    if (dom == NULL)
    {
        build_error_result(result, last_vir_error());
        return FALSE;
    }

    snap = virDomainSnapshotLookupByName(dom, name, 0);
    if (snap == NULL)
    {
        build_error_result(result, last_vir_error());
        virDomainFree(dom);
        return FALSE;
    }

    force = get_bool_param(self, event_name, params, "force", FALSE);
    flags = 0;
    if (force)
        flags |= VIR_DOMAIN_SNAPSHOT_REVERT_FORCE;

    if (virDomainRevertToSnapshot(snap, flags) < 0)
    {
        build_error_result(result, last_vir_error());
        virDomainSnapshotFree(snap);
        virDomainFree(dom);
        return FALSE;
    }

    virDomainSnapshotFree(snap);
    build_success_result(result);
    virDomainFree(dom);
    return TRUE;
}

static gboolean
handle_list_snapshots(PodVmVirtmanagerModule *self,
                      const gchar            *event_name,
                      GVariant               *params,
                      GVariant              **result)
{
    const gchar            *domain_id;
    virDomainPtr            dom;
    virDomainSnapshotPtr   *snaps;
    gint                    n_snaps;
    gint                    i;
    GVariantBuilder         rb;
    GString                *json;

    domain_id = get_string_param(self, event_name, params, "domain");
    if (domain_id == NULL)
    {
        build_error_result(result, "missing required parameter: domain");
        return FALSE;
    }

    dom = lookup_domain(self->conn, domain_id);
    if (dom == NULL)
    {
        build_error_result(result, last_vir_error());
        return FALSE;
    }

    snaps   = NULL;
    n_snaps = virDomainListAllSnapshots(dom, &snaps, 0);
    if (n_snaps < 0)
    {
        build_error_result(result, last_vir_error());
        virDomainFree(dom);
        return FALSE;
    }

    if (result != NULL)
    {
        json = g_string_new("[");
        for (i = 0; i < n_snaps; i++)
        {
            const char *snap_name;

            snap_name = virDomainSnapshotGetName(snaps[i]);
            if (i > 0)
                g_string_append_c(json, ',');
            g_string_append_printf(json, "\"%s\"",
                snap_name != NULL ? snap_name : "");
            virDomainSnapshotFree(snaps[i]);
        }
        g_string_append_c(json, ']');

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "snapshots",
                              pod_variant_new_string_lossy(json->str));
        g_variant_builder_add(&rb, "{sv}", "count",
                              g_variant_new_uint32((guint32)n_snaps));
        *result = g_variant_builder_end(&rb);

        g_string_free(json, TRUE);
    }
    else
    {
        for (i = 0; i < n_snaps; i++)
            virDomainSnapshotFree(snaps[i]);
    }

    free(snaps);
    virDomainFree(dom);
    return TRUE;
}

static gboolean
handle_migrate(PodVmVirtmanagerModule *self,
               const gchar            *event_name,
               GVariant               *params,
               GVariant              **result)
{
    const gchar  *domain_id;
    const gchar  *dest_uri;
    guint32       bandwidth;
    virDomainPtr  dom;
    gulong        flags;

    domain_id = get_string_param(self, event_name, params, "domain");
    dest_uri  = get_string_param(self, event_name, params, "dest_uri");
    if (domain_id == NULL || dest_uri == NULL)
    {
        build_error_result(result,
            "missing required parameter: domain and dest_uri");
        return FALSE;
    }

    dom = lookup_domain(self->conn, domain_id);
    if (dom == NULL)
    {
        build_error_result(result, last_vir_error());
        return FALSE;
    }

    bandwidth = get_uint32_param(self, event_name, params, "bandwidth_mbps", 0);

    flags = VIR_MIGRATE_LIVE | VIR_MIGRATE_PEER2PEER;

    if (virDomainMigrateToURI(dom, dest_uri, flags, NULL,
                               (unsigned long)bandwidth) < 0)
    {
        build_error_result(result, last_vir_error());
        virDomainFree(dom);
        return FALSE;
    }

    build_success_result(result);
    virDomainFree(dom);
    return TRUE;
}

static gboolean
handle_get_info(PodVmVirtmanagerModule *self,
                const gchar            *event_name,
                GVariant               *params,
                GVariant              **result)
{
    const gchar  *domain_id;
    virDomainPtr  dom;
    virDomainInfo info;
    gint          autostart_val;
    gboolean      persistent;
    GVariantBuilder rb;
    gchar        *max_mem_str;
    gchar        *mem_str;
    gchar        *cpu_time_str;

    domain_id = get_string_param(self, event_name, params, "domain");
    if (domain_id == NULL)
    {
        build_error_result(result, "missing required parameter: domain");
        return FALSE;
    }

    dom = lookup_domain(self->conn, domain_id);
    if (dom == NULL)
    {
        build_error_result(result, last_vir_error());
        return FALSE;
    }

    if (virDomainGetInfo(dom, &info) < 0)
    {
        build_error_result(result, last_vir_error());
        virDomainFree(dom);
        return FALSE;
    }

    autostart_val = 0;
    virDomainGetAutostart(dom, &autostart_val);
    persistent = (virDomainIsPersistent(dom) == 1);

    if (result != NULL)
    {
        max_mem_str  = g_strdup_printf("%lu", info.maxMem);
        mem_str      = g_strdup_printf("%lu", info.memory);
        cpu_time_str = g_strdup_printf("%llu",
            (unsigned long long)info.cpuTime);

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "state",
            pod_variant_new_string_lossy(domain_state_str(info.state)));
        g_variant_builder_add(&rb, "{sv}", "max_memory_kb",
            pod_variant_new_string_lossy(max_mem_str));
        g_variant_builder_add(&rb, "{sv}", "memory_kb",
            pod_variant_new_string_lossy(mem_str));
        g_variant_builder_add(&rb, "{sv}", "nr_virt_cpus",
            g_variant_new_uint32((guint32)info.nrVirtCpu));
        g_variant_builder_add(&rb, "{sv}", "cpu_time_ns",
            pod_variant_new_string_lossy(cpu_time_str));
        g_variant_builder_add(&rb, "{sv}", "autostart",
            g_variant_new_boolean(autostart_val != 0));
        g_variant_builder_add(&rb, "{sv}", "persistent",
            g_variant_new_boolean(persistent));
        *result = g_variant_builder_end(&rb);

        g_free(max_mem_str);
        g_free(mem_str);
        g_free(cpu_time_str);
    }

    virDomainFree(dom);
    return TRUE;
}

static gboolean
handle_get_xml(PodVmVirtmanagerModule *self,
               const gchar            *event_name,
               GVariant               *params,
               GVariant              **result)
{
    const gchar  *domain_id;
    gboolean      inactive;
    virDomainPtr  dom;
    gchar        *xml;
    guint         flags;
    GVariantBuilder rb;

    domain_id = get_string_param(self, event_name, params, "domain");
    if (domain_id == NULL)
    {
        build_error_result(result, "missing required parameter: domain");
        return FALSE;
    }

    dom = lookup_domain(self->conn, domain_id);
    if (dom == NULL)
    {
        build_error_result(result, last_vir_error());
        return FALSE;
    }

    inactive = get_bool_param(self, event_name, params, "inactive", FALSE);
    flags = inactive ? VIR_DOMAIN_XML_INACTIVE : 0;

    xml = virDomainGetXMLDesc(dom, flags);
    if (xml == NULL)
    {
        build_error_result(result, last_vir_error());
        virDomainFree(dom);
        return FALSE;
    }

    if (result != NULL)
    {
        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "xml",
            pod_variant_new_string_lossy(xml));
        *result = g_variant_builder_end(&rb);
    }

    free(xml);
    virDomainFree(dom);
    return TRUE;
}

static gboolean
handle_set_vcpus(PodVmVirtmanagerModule *self,
                 const gchar            *event_name,
                 GVariant               *params,
                 GVariant              **result)
{
    const gchar  *domain_id;
    guint32       count;
    gboolean      live;
    gboolean      config;
    virDomainPtr  dom;
    guint         flags;

    domain_id = get_string_param(self, event_name, params, "domain");
    if (domain_id == NULL)
    {
        build_error_result(result, "missing required parameter: domain");
        return FALSE;
    }

    count = get_uint32_param(self, event_name, params, "count", 0);
    if (count == 0)
    {
        build_error_result(result, "missing or invalid required parameter: count");
        return FALSE;
    }

    dom = lookup_domain(self->conn, domain_id);
    if (dom == NULL)
    {
        build_error_result(result, last_vir_error());
        return FALSE;
    }

    live   = get_bool_param(self, event_name, params, "live", TRUE);
    config = get_bool_param(self, event_name, params, "config", FALSE);

    flags = 0;
    if (live)
        flags |= VIR_DOMAIN_AFFECT_LIVE;
    if (config)
        flags |= VIR_DOMAIN_AFFECT_CONFIG;
    if (flags == 0)
        flags = VIR_DOMAIN_AFFECT_LIVE;

    if (virDomainSetVcpusFlags(dom, (unsigned int)count, flags) < 0)
    {
        build_error_result(result, last_vir_error());
        virDomainFree(dom);
        return FALSE;
    }

    build_success_result(result);
    virDomainFree(dom);
    return TRUE;
}

static gboolean
handle_set_memory(PodVmVirtmanagerModule *self,
                  const gchar            *event_name,
                  GVariant               *params,
                  GVariant              **result)
{
    const gchar  *domain_id;
    guint32       memory_kb;
    gboolean      live;
    gboolean      config;
    virDomainPtr  dom;
    guint         flags;

    domain_id = get_string_param(self, event_name, params, "domain");
    if (domain_id == NULL)
    {
        build_error_result(result, "missing required parameter: domain");
        return FALSE;
    }

    memory_kb = get_uint32_param(self, event_name, params, "memory_kb", 0);
    if (memory_kb == 0)
    {
        build_error_result(result, "missing or invalid required parameter: memory_kb");
        return FALSE;
    }

    dom = lookup_domain(self->conn, domain_id);
    if (dom == NULL)
    {
        build_error_result(result, last_vir_error());
        return FALSE;
    }

    live   = get_bool_param(self, event_name, params, "live", TRUE);
    config = get_bool_param(self, event_name, params, "config", FALSE);

    flags = 0;
    if (live)
        flags |= VIR_DOMAIN_AFFECT_LIVE;
    if (config)
        flags |= VIR_DOMAIN_AFFECT_CONFIG;
    if (flags == 0)
        flags = VIR_DOMAIN_AFFECT_LIVE;

    if (virDomainSetMemoryFlags(dom, (unsigned long)memory_kb, flags) < 0)
    {
        build_error_result(result, last_vir_error());
        virDomainFree(dom);
        return FALSE;
    }

    build_success_result(result);
    virDomainFree(dom);
    return TRUE;
}

static gboolean
handle_attach_device(PodVmVirtmanagerModule *self,
                     const gchar            *event_name,
                     GVariant               *params,
                     GVariant              **result)
{
    const gchar  *domain_id;
    const gchar  *xml;
    virDomainPtr  dom;

    domain_id = get_string_param(self, event_name, params, "domain");
    xml       = get_string_param(self, event_name, params, "xml");
    if (domain_id == NULL || xml == NULL)
    {
        build_error_result(result,
            "missing required parameter: domain and xml");
        return FALSE;
    }

    dom = lookup_domain(self->conn, domain_id);
    if (dom == NULL)
    {
        build_error_result(result, last_vir_error());
        return FALSE;
    }

    if (virDomainAttachDeviceFlags(dom, xml,
            VIR_DOMAIN_AFFECT_LIVE) < 0)
    {
        build_error_result(result, last_vir_error());
        virDomainFree(dom);
        return FALSE;
    }

    build_success_result(result);
    virDomainFree(dom);
    return TRUE;
}

/*
 * Composes the <filesystem> device XML for a shared host directory.
 *
 * attach_device already accepts raw device XML, so this is not about
 * capability -- it is about who writes the XML.  Leaving it to callers
 * means every consumer hand-rolls the same element, gets the accessmode
 * wrong, and finds out at runtime when the guest cannot see the share.
 *
 * virtiofs needs shared memory configured on the domain (a <memoryBacking>
 * with access mode shared) or the attach is rejected; 9p does not, which is
 * why it stays available as a fallback.
 */
static gchar *
build_filesystem_xml(const gchar *source,
                     const gchar *target,
                     const gchar *driver,
                     gboolean     read_only)
{
    const gchar *driver_type = (g_strcmp0(driver, "9p") == 0)
                               ? "path" : "virtiofs";
    g_autofree gchar *escaped_source = g_markup_escape_text(source, -1);
    g_autofree gchar *escaped_target = g_markup_escape_text(target, -1);

    return g_strdup_printf(
        "<filesystem type='mount' accessmode='passthrough'>\n"
        "  <driver type='%s'/>\n"
        "  <source dir='%s'/>\n"
        "  <target dir='%s'/>\n"
        "%s"
        "</filesystem>",
        driver_type, escaped_source, escaped_target,
        read_only ? "  <readonly/>\n" : "");
}

/*
 * Which libvirt flags to use for a device change.
 *
 * The default is live AND config.  attach_device passes VIR_DOMAIN_AFFECT_LIVE
 * alone, which means the change evaporates on the next boot -- fine for a
 * one-off hot-plug, wrong for a mount somebody put in a configuration file
 * and expects to still be there tomorrow.
 *
 * An inactive domain cannot take a live change at all, so asking for one
 * would fail; config-only is the only thing that can work there.
 */
static unsigned int
device_change_flags(PodVmVirtmanagerModule *self,
                    const gchar            *event_name,
                    virDomainPtr            dom,
                    GVariant               *params)
{
    gboolean want_live   = get_bool_param(self, event_name, params,
                                          "live", TRUE);
    gboolean want_config = get_bool_param(self, event_name, params,
                                          "config", TRUE);
    unsigned int flags = 0;

    if (virDomainIsActive(dom) != 1)
        want_live = FALSE;

    if (want_live)
        flags |= VIR_DOMAIN_AFFECT_LIVE;
    if (want_config)
        flags |= VIR_DOMAIN_AFFECT_CONFIG;

    /* Neither would be a no-op that still reports success. */
    if (flags == 0)
        flags = VIR_DOMAIN_AFFECT_CONFIG;

    return flags;
}

static gboolean
handle_attach_filesystem(PodVmVirtmanagerModule *self,
                         const gchar            *event_name,
                         GVariant               *params,
                         GVariant              **result)
{
    const gchar  *domain_id;
    const gchar  *source;
    const gchar  *target;
    const gchar  *driver;
    g_autofree gchar *xml = NULL;
    virDomainPtr  dom;

    domain_id = get_string_param(self, event_name, params, "domain");
    source    = get_string_param(self, event_name, params, "source");
    target    = get_string_param(self, event_name, params, "target");
    driver    = get_string_param(self, event_name, params, "driver");

    if (domain_id == NULL || source == NULL || target == NULL)
    {
        build_error_result(result,
            "missing required parameter: domain, source and target");
        return FALSE;
    }

    dom = lookup_domain(self->conn, domain_id);
    if (dom == NULL)
    {
        build_error_result(result, last_vir_error());
        return FALSE;
    }

    xml = build_filesystem_xml(source, target, driver,
                               get_bool_param(self, event_name, params,
                                              "read_only", FALSE));

    if (virDomainAttachDeviceFlags(dom, xml,
                                   device_change_flags(self, event_name, dom, params)) < 0)
    {
        build_error_result(result, last_vir_error());
        virDomainFree(dom);
        return FALSE;
    }

    build_success_result(result);
    virDomainFree(dom);
    return TRUE;
}

static gboolean
handle_detach_filesystem(PodVmVirtmanagerModule *self,
                         const gchar            *event_name,
                         GVariant               *params,
                         GVariant              **result)
{
    const gchar  *domain_id;
    const gchar  *target;
    const gchar  *driver;
    g_autofree gchar *xml = NULL;
    virDomainPtr  dom;

    domain_id = get_string_param(self, event_name, params, "domain");
    target    = get_string_param(self, event_name, params, "target");
    driver    = get_string_param(self, event_name, params, "driver");

    if (domain_id == NULL || target == NULL)
    {
        build_error_result(result,
            "missing required parameter: domain and target");
        return FALSE;
    }

    dom = lookup_domain(self->conn, domain_id);
    if (dom == NULL)
    {
        build_error_result(result, last_vir_error());
        return FALSE;
    }

    /*
     * libvirt matches the device to detach on its <target dir=...>, so the
     * source it is given is irrelevant -- but the element still has to
     * parse, hence a placeholder rather than an empty one.
     */
    xml = build_filesystem_xml("/", target, driver, FALSE);

    if (virDomainDetachDeviceFlags(dom, xml,
                                   device_change_flags(self, event_name, dom, params)) < 0)
    {
        build_error_result(result, last_vir_error());
        virDomainFree(dom);
        return FALSE;
    }

    build_success_result(result);
    virDomainFree(dom);
    return TRUE;
}

static gboolean
handle_detach_device(PodVmVirtmanagerModule *self,
                     const gchar            *event_name,
                     GVariant               *params,
                     GVariant              **result)
{
    const gchar  *domain_id;
    const gchar  *xml;
    virDomainPtr  dom;

    domain_id = get_string_param(self, event_name, params, "domain");
    xml       = get_string_param(self, event_name, params, "xml");
    if (domain_id == NULL || xml == NULL)
    {
        build_error_result(result,
            "missing required parameter: domain and xml");
        return FALSE;
    }

    dom = lookup_domain(self->conn, domain_id);
    if (dom == NULL)
    {
        build_error_result(result, last_vir_error());
        return FALSE;
    }

    if (virDomainDetachDeviceFlags(dom, xml,
            VIR_DOMAIN_AFFECT_LIVE) < 0)
    {
        build_error_result(result, last_vir_error());
        virDomainFree(dom);
        return FALSE;
    }

    build_success_result(result);
    virDomainFree(dom);
    return TRUE;
}

static gboolean
handle_list_domains(PodVmVirtmanagerModule *self,
                    const gchar            *event_name,
                    GVariant               *params,
                    GVariant              **result)
{
    const gchar    *state_filter;
    virDomainPtr   *doms;
    gint            n_doms;
    gint            i;
    guint           flags;
    GVariantBuilder rb;
    GString        *json;

    state_filter = get_string_param(self, event_name, params, "state");

    flags = 0;
    if (state_filter == NULL || g_strcmp0(state_filter, "all") == 0)
    {
        flags = VIR_CONNECT_LIST_DOMAINS_ACTIVE |
                VIR_CONNECT_LIST_DOMAINS_INACTIVE;
    }
    else if (g_strcmp0(state_filter, "running") == 0)
    {
        flags = VIR_CONNECT_LIST_DOMAINS_ACTIVE;
    }
    else if (g_strcmp0(state_filter, "inactive") == 0)
    {
        flags = VIR_CONNECT_LIST_DOMAINS_INACTIVE;
    }
    else
    {
        flags = VIR_CONNECT_LIST_DOMAINS_ACTIVE |
                VIR_CONNECT_LIST_DOMAINS_INACTIVE;
    }

    doms   = NULL;
    n_doms = virConnectListAllDomains(self->conn, &doms, flags);
    if (n_doms < 0)
    {
        build_error_result(result, last_vir_error());
        return FALSE;
    }

    if (result != NULL)
    {
        json = g_string_new("[");
        for (i = 0; i < n_doms; i++)
        {
            virDomainInfo info;
            const char   *name;
            char          uuid[VIR_UUID_STRING_BUFLEN];
            gint          id_val;

            name = virDomainGetName(doms[i]);
            virDomainGetUUIDString(doms[i], uuid);
            id_val = virDomainGetID(doms[i]);

            if (i > 0)
                g_string_append_c(json, ',');

            if (virDomainGetInfo(doms[i], &info) == 0)
            {
                g_string_append_printf(json,
                    "{\"name\":\"%s\",\"uuid\":\"%s\",\"id\":%d,"
                    "\"state\":\"%s\",\"memory_kb\":%lu,\"vcpus\":%u}",
                    name != NULL ? name : "",
                    uuid,
                    id_val,
                    domain_state_str(info.state),
                    info.memory,
                    info.nrVirtCpu);
            }
            else
            {
                g_string_append_printf(json,
                    "{\"name\":\"%s\",\"uuid\":\"%s\",\"id\":%d}",
                    name != NULL ? name : "",
                    uuid,
                    id_val);
            }

            virDomainFree(doms[i]);
        }
        g_string_append_c(json, ']');

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "domains",
                              pod_variant_new_string_lossy(json->str));
        g_variant_builder_add(&rb, "{sv}", "count",
                              g_variant_new_uint32((guint32)n_doms));
        *result = g_variant_builder_end(&rb);

        g_string_free(json, TRUE);
    }
    else
    {
        for (i = 0; i < n_doms; i++)
            virDomainFree(doms[i]);
    }

    free(doms);
    return TRUE;
}

static gboolean
handle_define_xml(PodVmVirtmanagerModule *self,
                  const gchar            *event_name,
                  GVariant               *params,
                  GVariant              **result)
{
    const gchar  *xml;
    virDomainPtr  dom;
    GVariantBuilder rb;

    xml = get_string_param(self, event_name, params, "xml");
    if (xml == NULL)
    {
        build_error_result(result, "missing required parameter: xml");
        return FALSE;
    }

    dom = virDomainDefineXML(self->conn, xml);
    if (dom == NULL)
    {
        build_error_result(result, last_vir_error());
        return FALSE;
    }

    if (result != NULL)
    {
        const char *name;

        name = virDomainGetName(dom);

        g_variant_builder_init(&rb, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&rb, "{sv}", "success",
                              g_variant_new_boolean(TRUE));
        g_variant_builder_add(&rb, "{sv}", "domain_name",
                              pod_variant_new_string_lossy(name != NULL ? name : ""));
        g_variant_builder_add(&rb, "{sv}", "error",
                              g_variant_new_string(""));
        *result = g_variant_builder_end(&rb);
    }

    virDomainFree(dom);
    return TRUE;
}

/*
 * Removes a domain's definition.
 *
 * The counterpart to define_xml, and its absence is why a caller that
 * created a domain had no way to un-create one: the definition outlives
 * the process that made it, so "clean up after yourself" was not
 * expressible through this module at all.
 *
 * A running domain is refused rather than destroyed.  Undefining one is
 * legal in libvirt -- it becomes transient and disappears at shutdown --
 * which is a surprising thing to happen behind the back of a caller who
 * asked to remove a definition, not to end a session. Destroy it first
 * and the intent is explicit.
 */
static gboolean
handle_undefine(PodVmVirtmanagerModule *self,
                const gchar            *event_name,
                GVariant               *params,
                GVariant              **result)
{
    const gchar  *domain_id;
    virDomainPtr  dom;
    gboolean      storage;
    guint         flags = 0;
    int           rc;

    domain_id = get_string_param(self, event_name, params, "domain");
    if (domain_id == NULL)
    {
        build_error_result(result, "missing required parameter: domain");
        return FALSE;
    }

    dom = lookup_domain(self->conn, domain_id);
    if (dom == NULL)
    {
        build_error_result(result, last_vir_error());
        return FALSE;
    }

    if (virDomainIsActive(dom) == 1)
    {
        build_error_result(result,
                           "domain is running; destroy or shutdown it "
                           "before undefining, so that ending the session "
                           "is something the caller asked for");
        virDomainFree(dom);
        return FALSE;
    }

    /*
     * Managed save state and snapshot metadata block an undefine and are
     * removed with it by default.  libvirt refuses outright when they are
     * present and the flags are absent, which reads as "the domain is
     * busy" rather than "there is a saved image beside it".
     */
    storage = get_bool_param(self, event_name, params, "storage", TRUE);

    if (storage)
        flags = VIR_DOMAIN_UNDEFINE_MANAGED_SAVE |
                VIR_DOMAIN_UNDEFINE_SNAPSHOTS_METADATA |
                VIR_DOMAIN_UNDEFINE_CHECKPOINTS_METADATA |
                VIR_DOMAIN_UNDEFINE_NVRAM;

    rc = (flags != 0) ? virDomainUndefineFlags(dom, flags)
                      : virDomainUndefine(dom);

    if (rc < 0)
    {
        build_error_result(result, last_vir_error());
        virDomainFree(dom);
        return FALSE;
    }

    build_success_result(result);
    virDomainFree(dom);
    return TRUE;
}

/* ================================================================
 * PodEventHandler interface implementation
 * ================================================================ */

/* One action, on the connection the caller holds. */
static gboolean
vm_run_action(PodVmVirtmanagerModule  *self,
              const gchar             *event_name,
              GVariant                *params,
              GVariant               **result)
{
    if (g_strcmp0(event_name, "start") == 0)
        return handle_start(self, event_name, params, result);
    if (g_strcmp0(event_name, "shutdown") == 0)
        return handle_shutdown(self, event_name, params, result);
    if (g_strcmp0(event_name, "destroy") == 0)
        return handle_destroy(self, event_name, params, result);
    if (g_strcmp0(event_name, "reboot") == 0)
        return handle_reboot(self, event_name, params, result);
    if (g_strcmp0(event_name, "reset") == 0)
        return handle_reset(self, event_name, params, result);
    if (g_strcmp0(event_name, "suspend") == 0)
        return handle_suspend(self, event_name, params, result);
    if (g_strcmp0(event_name, "resume") == 0)
        return handle_resume(self, event_name, params, result);
    if (g_strcmp0(event_name, "save") == 0)
        return handle_save(self, event_name, params, result);
    if (g_strcmp0(event_name, "restore") == 0)
        return handle_restore(self, event_name, params, result);
    if (g_strcmp0(event_name, "create_snapshot") == 0)
        return handle_create_snapshot(self, event_name, params, result);
    if (g_strcmp0(event_name, "delete_snapshot") == 0)
        return handle_delete_snapshot(self, event_name, params, result);
    if (g_strcmp0(event_name, "revert_snapshot") == 0)
        return handle_revert_snapshot(self, event_name, params, result);
    if (g_strcmp0(event_name, "list_snapshots") == 0)
        return handle_list_snapshots(self, event_name, params, result);
    if (g_strcmp0(event_name, "migrate") == 0)
        return handle_migrate(self, event_name, params, result);
    if (g_strcmp0(event_name, "get_info") == 0)
        return handle_get_info(self, event_name, params, result);
    if (g_strcmp0(event_name, "get_xml") == 0)
        return handle_get_xml(self, event_name, params, result);
    if (g_strcmp0(event_name, "set_vcpus") == 0)
        return handle_set_vcpus(self, event_name, params, result);
    if (g_strcmp0(event_name, "set_memory") == 0)
        return handle_set_memory(self, event_name, params, result);
    if (g_strcmp0(event_name, "attach_device") == 0)
        return handle_attach_device(self, event_name, params, result);
    if (g_strcmp0(event_name, "attach_filesystem") == 0)
        return handle_attach_filesystem(self, event_name, params, result);
    if (g_strcmp0(event_name, "detach_filesystem") == 0)
        return handle_detach_filesystem(self, event_name, params, result);
    if (g_strcmp0(event_name, "detach_device") == 0)
        return handle_detach_device(self, event_name, params, result);
    if (g_strcmp0(event_name, "list_domains") == 0)
        return handle_list_domains(self, event_name, params, result);
    if (g_strcmp0(event_name, "define_xml") == 0)
        return handle_define_xml(self, event_name, params, result);
    if (g_strcmp0(event_name, "undefine") == 0)
        return handle_undefine(self, event_name, params, result);

    /* Should be unreachable — all known handlers are dispatched above and
     * unknown names are rejected before the connection check. */
    return FALSE;
}

static gboolean
pod_vm_virtmanager_module_handle_event(PodEventHandler  *handler,
                                       const gchar      *event_name,
                                       GVariant         *event_data,
                                       GVariant         *params,
                                       GVariant        **result)
{
    PodVmVirtmanagerModule *self;
    g_autoptr(GError)       error = NULL;
    gboolean                ok;

    (void)event_data;

    self = POD_VM_VIRTMANAGER_MODULE(handler);

    if (result != NULL)
        *result = NULL;

    /* Reject unknown handler names before checking the connection so that
     * callers always get the warning regardless of connection state. */
    if (!g_strv_contains(vm_handler_names(), event_name))
    {
        g_warning("VmVirtmanagerModule: unknown handler '%s'", event_name);
        return FALSE;
    }

    /* Validate primary required parameters before checking the connection.
     * This ensures callers receive a warning for missing params regardless
     * of whether libvirt is available, making the errors testable in unit
     * tests where no real connection exists. */
    {
        /* Map of handler name → its primary required parameter */
        static const struct { const gchar *handler; const gchar *param; }
        req[] = {
            { "start",           "domain" },
            { "shutdown",        "domain" },
            { "destroy",         "domain" },
            { "reboot",          "domain" },
            { "reset",           "domain" },
            { "suspend",         "domain" },
            { "resume",          "domain" },
            { "save",            "domain" },
            { "restore",         "path"   },
            { "create_snapshot", "domain" },
            { "delete_snapshot", "domain" },
            { "revert_snapshot", "domain" },
            { "list_snapshots",  "domain" },
            { "migrate",         "domain" },
            { "get_info",        "domain" },
            { "get_xml",         "domain" },
            { "set_vcpus",       "domain" },
            { "set_memory",      "domain" },
            { "attach_device",   "domain" },
            { "detach_device",   "domain" },
            { "attach_filesystem", "domain" },
            { "detach_filesystem", "domain" },
            { "define_xml",      "xml"    },
            { NULL, NULL }
        };
        guint k;

        for (k = 0; req[k].handler != NULL; k++)
        {
            if (g_strcmp0(event_name, req[k].handler) == 0)
            {
                if (get_string_param(self, event_name, params,
                                     req[k].param) == NULL)
                {
                    g_warning("VmVirtmanagerModule: %s: %s parameter is "
                              "required", event_name, req[k].param);
                    build_error_result(result,
                                       "missing required parameter");
                    return FALSE;
                }
                break;
            }
        }
    }

    if (!vm_hold_connection(self, &error))
    {
        build_error_result(result, error->message);
        return FALSE;
    }
    ok = vm_run_action(self, event_name, params, result);
    vm_release_connection(self);

    return ok;
}

static const gchar *const *
pod_vm_virtmanager_module_get_supported_handlers(PodEventHandler *handler)
{
    (void)handler;
    return vm_handler_names();
}

static const PodHandlerParamInfo *
pod_vm_virtmanager_module_get_handler_params(PodEventHandler *self,
                                             const gchar     *handler_name,
                                             guint           *n_params)
{
    (void)self;

    if (g_strcmp0(handler_name, "start") == 0)
    {
        *n_params = G_N_ELEMENTS(start_params);
        return start_params;
    }
    if (g_strcmp0(handler_name, "shutdown") == 0)
    {
        *n_params = G_N_ELEMENTS(shutdown_params);
        return shutdown_params;
    }
    if (g_strcmp0(handler_name, "destroy") == 0)
    {
        *n_params = G_N_ELEMENTS(destroy_params);
        return destroy_params;
    }
    if (g_strcmp0(handler_name, "reboot") == 0)
    {
        *n_params = G_N_ELEMENTS(reboot_params);
        return reboot_params;
    }
    if (g_strcmp0(handler_name, "reset") == 0)
    {
        *n_params = G_N_ELEMENTS(reset_params);
        return reset_params;
    }
    if (g_strcmp0(handler_name, "suspend") == 0)
    {
        *n_params = G_N_ELEMENTS(suspend_params);
        return suspend_params;
    }
    if (g_strcmp0(handler_name, "resume") == 0)
    {
        *n_params = G_N_ELEMENTS(resume_params);
        return resume_params;
    }
    if (g_strcmp0(handler_name, "save") == 0)
    {
        *n_params = G_N_ELEMENTS(save_params);
        return save_params;
    }
    if (g_strcmp0(handler_name, "restore") == 0)
    {
        *n_params = G_N_ELEMENTS(restore_params);
        return restore_params;
    }
    if (g_strcmp0(handler_name, "create_snapshot") == 0)
    {
        *n_params = G_N_ELEMENTS(create_snapshot_params);
        return create_snapshot_params;
    }
    if (g_strcmp0(handler_name, "delete_snapshot") == 0)
    {
        *n_params = G_N_ELEMENTS(delete_snapshot_params);
        return delete_snapshot_params;
    }
    if (g_strcmp0(handler_name, "revert_snapshot") == 0)
    {
        *n_params = G_N_ELEMENTS(revert_snapshot_params);
        return revert_snapshot_params;
    }
    if (g_strcmp0(handler_name, "list_snapshots") == 0)
    {
        *n_params = G_N_ELEMENTS(list_snapshots_params);
        return list_snapshots_params;
    }
    if (g_strcmp0(handler_name, "migrate") == 0)
    {
        *n_params = G_N_ELEMENTS(migrate_params);
        return migrate_params;
    }
    if (g_strcmp0(handler_name, "get_info") == 0)
    {
        *n_params = G_N_ELEMENTS(get_info_params);
        return get_info_params;
    }
    if (g_strcmp0(handler_name, "get_xml") == 0)
    {
        *n_params = G_N_ELEMENTS(get_xml_params);
        return get_xml_params;
    }
    if (g_strcmp0(handler_name, "set_vcpus") == 0)
    {
        *n_params = G_N_ELEMENTS(set_vcpus_params);
        return set_vcpus_params;
    }
    if (g_strcmp0(handler_name, "set_memory") == 0)
    {
        *n_params = G_N_ELEMENTS(set_memory_params);
        return set_memory_params;
    }
    if (g_strcmp0(handler_name, "attach_device") == 0)
    {
        *n_params = G_N_ELEMENTS(attach_device_params);
        return attach_device_params;
    }
    if (g_strcmp0(handler_name, "detach_device") == 0)
    {
        *n_params = G_N_ELEMENTS(detach_device_params);
        return detach_device_params;
    }
    if (g_strcmp0(handler_name, "list_domains") == 0)
    {
        *n_params = G_N_ELEMENTS(list_domains_params);
        return list_domains_params;
    }
    if (g_strcmp0(handler_name, "attach_filesystem") == 0)
    {
        *n_params = G_N_ELEMENTS(attach_filesystem_params);
        return attach_filesystem_params;
    }

    if (g_strcmp0(handler_name, "detach_filesystem") == 0)
    {
        *n_params = G_N_ELEMENTS(detach_filesystem_params);
        return detach_filesystem_params;
    }

    if (g_strcmp0(handler_name, "define_xml") == 0)
    {
        *n_params = G_N_ELEMENTS(define_xml_params);
        return define_xml_params;
    }
    if (g_strcmp0(handler_name, "undefine") == 0)
    {
        *n_params = G_N_ELEMENTS(undefine_params);
        return undefine_params;
    }

    *n_params = 0;
    return NULL;
}

static const PodHandlerReturnInfo *
pod_vm_virtmanager_module_get_handler_return_fields(PodEventHandler *handler,
                                                    const gchar     *handler_name,
                                                    guint           *n_fields)
{
    (void)handler;

    /* Most handlers share the same success/error return pattern */
    if (g_strcmp0(handler_name, "start") == 0 ||
        g_strcmp0(handler_name, "shutdown") == 0 ||
        g_strcmp0(handler_name, "destroy") == 0 ||
        g_strcmp0(handler_name, "reboot") == 0 ||
        g_strcmp0(handler_name, "reset") == 0 ||
        g_strcmp0(handler_name, "suspend") == 0 ||
        g_strcmp0(handler_name, "resume") == 0 ||
        g_strcmp0(handler_name, "save") == 0 ||
        g_strcmp0(handler_name, "restore") == 0 ||
        g_strcmp0(handler_name, "create_snapshot") == 0 ||
        g_strcmp0(handler_name, "delete_snapshot") == 0 ||
        g_strcmp0(handler_name, "revert_snapshot") == 0 ||
        g_strcmp0(handler_name, "migrate") == 0 ||
        g_strcmp0(handler_name, "set_vcpus") == 0 ||
        g_strcmp0(handler_name, "set_memory") == 0 ||
        g_strcmp0(handler_name, "attach_device") == 0 ||
        g_strcmp0(handler_name, "detach_device") == 0 ||
        /*
         * These three answered with no return fields at all while their
         * bodies call build_success_result()/build_error_result() like
         * every other one above -- so the LSP and the help had nothing
         * to say about what they give back.
         */
        g_strcmp0(handler_name, "attach_filesystem") == 0 ||
        g_strcmp0(handler_name, "detach_filesystem") == 0 ||
        g_strcmp0(handler_name, "undefine") == 0)
    {
        *n_fields = G_N_ELEMENTS(success_error_return);
        return success_error_return;
    }

    if (g_strcmp0(handler_name, "list_snapshots") == 0)
    {
        *n_fields = G_N_ELEMENTS(list_snapshots_return);
        return list_snapshots_return;
    }
    if (g_strcmp0(handler_name, "get_info") == 0)
    {
        *n_fields = G_N_ELEMENTS(get_info_return);
        return get_info_return;
    }
    if (g_strcmp0(handler_name, "get_xml") == 0)
    {
        *n_fields = G_N_ELEMENTS(get_xml_return);
        return get_xml_return;
    }
    if (g_strcmp0(handler_name, "list_domains") == 0)
    {
        *n_fields = G_N_ELEMENTS(list_domains_return);
        return list_domains_return;
    }
    if (g_strcmp0(handler_name, "define_xml") == 0)
    {
        *n_fields = G_N_ELEMENTS(define_xml_return);
        return define_xml_return;
    }

    *n_fields = 0;
    return NULL;
}

/*
 * The HANDLERS section of `help-module vm_virtmanager`, built from the
 * table above and from the same param/return introspection the language
 * server reads.  Writing it out a second time by hand is what produced
 * a count of 22 over a list of 24 with `undefine` in neither.
 */
gchar *
pod_vm_virtmanager_handlers_help(void)
{
    GString *text;
    gsize    i;

    text = g_string_new(NULL);
    g_string_append_printf(text,
                           "HANDLERS - %u VM management operations\n\n",
                           (guint)G_N_ELEMENTS(vm_handlers));

    for (i = 0; i < G_N_ELEMENTS(vm_handlers); i++)
    {
        const PodHandlerParamInfo  *params;
        const PodHandlerReturnInfo *returns;
        guint                       n = 0;
        guint                       p;

        g_string_append_printf(text, "  %-26s %s\n",
                               vm_handlers[i].name, vm_handlers[i].summary);

        params = pod_vm_virtmanager_module_get_handler_params(
            NULL, vm_handlers[i].name, &n);

        for (p = 0; p < n; p++)
            g_string_append_printf(text, "    %s (%s, %s): %s\n",
                                   params[p].name,
                                   params[p].type_name,
                                   params[p].required ? "required" : "optional",
                                   params[p].description);

        if (n == 0)
            g_string_append(text, "    Params: none\n");

        n = 0;
        returns = pod_vm_virtmanager_module_get_handler_return_fields(
            NULL, vm_handlers[i].name, &n);

        for (p = 0; p < n; p++)
            g_string_append_printf(text, "    -> %s (%s): %s\n",
                                   returns[p].name,
                                   returns[p].type_name,
                                   returns[p].description);

        g_string_append_c(text, '\n');
    }

    return g_string_free(text, FALSE);
}

void
pod_vm_virtmanager_module_event_handler_init(PodEventHandlerInterface *iface)
{
    iface->handle_event              = pod_vm_virtmanager_module_handle_event;
    iface->get_supported_handlers    = pod_vm_virtmanager_module_get_supported_handlers;
    iface->get_handler_params        = pod_vm_virtmanager_module_get_handler_params;
    iface->get_handler_return_fields = pod_vm_virtmanager_module_get_handler_return_fields;
}
