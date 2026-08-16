/*
 * crispy-handler.c - Example crispy handler script
 *
 * This file is loaded via "crispy include" or crispy->run_file()
 * in a .pod file. The entry function receives event data and can
 * return results via the crispy context API.
 *
 * Build: Automatically compiled by podomation's crispy module at
 *        runtime using GCC. The .so is cached by SHA256.
 *
 * API: Include <pod-crispy-context.h> for the full context API.
 *      The __ctx variable is injected automatically.
 */

#include <pod-crispy-context.h>
#include <stdio.h>
#include <string.h>

/*
 * `crispy include` and crispy->run_file() call the default entry point,
 * which is named pod_crispy_entry and returns gint.
 *
 * POD_CRISPY_HANDLER(name) is for the OTHER form: it declares
 * pod_crispy_fn_<name>, which crispy->run_fn(function: "<name>") looks
 * up by name. A file included with `crispy include` needs the entry
 * point below, so define it directly.
 */
G_MODULE_EXPORT gint
pod_crispy_entry(PodCrispyContext *__ctx)
{
    const gchar *count;

    /* Read event data fields */
    count = pod_crispy_get_event_field(pod_crispy_ctx(), "tick_count");
    if (count != NULL)
    {
        printf("Tick count: %s\n", count);
    }
    else
    {
        printf("Tick! (no count in event data)\n");
    }

    /* Return a result that can be captured with res := */
    pod_crispy_set_result(pod_crispy_ctx(), "status", "ok");
    pod_crispy_set_result(pod_crispy_ctx(), "message", "processed");

    return 0;
}
