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
 * POD_CRISPY_HANDLER(name) expands to:
 *   void pod_crispy_entry(PodCrispyContext *__ctx)
 *
 * This is the default entry point called by crispy->run_file()
 * and inline crispy {} blocks.
 */
POD_CRISPY_HANDLER(tick_handler)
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
}
