/*
 * crispy-source.c - Example crispy event source script
 *
 * A source-mode crispy script runs in its own thread and fires
 * events back to the engine. Use this pattern for custom hardware
 * polling, network listeners, or anything that needs a long-lived
 * background loop.
 *
 * Load via: crispy source "crispy-source.c" as my_sensor { ... };
 *
 * API: Include <pod-crispy-context.h> for the full context API.
 */

#include <pod-crispy-context.h>
#include <stdio.h>

/*
 * Declare which events this source can emit.
 * The engine uses this array to know what events to listen for.
 */
POD_CRISPY_SOURCE_EVENTS("on_reading", "on_error")

/*
 * The source run function. Called in a dedicated thread.
 * Loop until pod_crispy_should_run() returns FALSE (engine shutdown).
 */
static void
source_run(PodCrispyContext *ctx)
{
    const gchar *interval_str;
    guint        interval_ms = 1000;

    /* Read config passed from the .pod file */
    interval_str = pod_crispy_get_config(ctx, "interval");
    if (interval_str != NULL)
        interval_ms = (guint)g_ascii_strtoull(interval_str, NULL, 10);

    printf("Crispy source started (interval: %u ms)\n", interval_ms);

    while (pod_crispy_should_run(ctx))
    {
        /* Simulate reading a sensor */
        pod_crispy_set_result(ctx, "temperature", "72.5");
        pod_crispy_set_result(ctx, "unit", "fahrenheit");

        /* Fire the event — dispatched thread-safely to the engine */
        pod_crispy_fire_event(ctx, "on_reading");

        /* Sleep for the configured interval */
        g_usleep(interval_ms * 1000);
    }

    printf("Crispy source stopped\n");
}
