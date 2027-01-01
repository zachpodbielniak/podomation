/*
 * pod-test-cpu.h - What a thread has used of a processor, and without JIT
 *
 * Copyright (C) 2027
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#pragma once

#include <glib.h>
#include <sys/prctl.h>
#include <time.h>

/* Of this thread, and not the time that has passed: the machine may be busy
 * with others. */
G_GNUC_UNUSED static gint64
pod_test_cpu_ms(void)
{
	struct timespec now;

	g_assert_cmpint(clock_gettime(CLOCK_THREAD_CPUTIME_ID, &now), ==, 0);
	return (gint64)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

/* How many of them a test may take. AddressSanitizer has a strstr() of its
 * own that measures all that is left of a text each time, so that going from
 * one place to the next with it takes time by the square of the text, which
 * nothing here can help. */
#ifdef __SANITIZE_ADDRESS__
#define POD_TEST_CPU_LIMIT(ms) ((ms) * 30)
#else
#define POD_TEST_CPU_LIMIT(ms) (ms)
#endif

#ifndef PR_SET_MDWE
#define PR_SET_MDWE 65
#endif
#ifndef PR_MDWE_REFUSE_EXEC_GAIN
#define PR_MDWE_REFUSE_EXEC_GAIN 1
#endif

/*
 * Has the system refuse this process memory that it can both write and run,
 * as it does a service with MemoryDenyWriteExecute=yes. PCRE2 then compiles
 * no pattern to machine code, and says nothing about it. There is no way
 * back, so it is for g_test_trap_subprocess().
 *
 * Returns: %FALSE, with the test skipped, if the system cannot
 */
G_GNUC_UNUSED static gboolean
pod_test_refuse_jit(void)
{
	if (prctl(PR_SET_MDWE, PR_MDWE_REFUSE_EXEC_GAIN, 0, 0, 0) == 0)
		return TRUE;
	g_test_skip("the system cannot refuse executable memory");
	return FALSE;
}

/* Runs the test function it is called from once more, without JIT, and is
 * %TRUE there. */
#define POD_TEST_WITHOUT_JIT(seconds)                                     \
	(g_test_subprocess()                                              \
	 ? pod_test_refuse_jit()                                          \
	 : (g_test_trap_subprocess(NULL, (seconds) * G_USEC_PER_SEC,      \
	                           G_TEST_SUBPROCESS_DEFAULT),            \
	    g_test_trap_assert_passed(), FALSE))

/* Name @i of those g_str_hash() has one value for: "az" and "bY" are the same
 * to it, and so is whatever is made of them. */
G_GNUC_UNUSED static gchar *
pod_test_colliding(guint i)
{
	GString *name = g_string_new(NULL);
	guint    bit;

	for (bit = 0; bit < 17; bit++)
		g_string_append(name, (i >> bit) & 1 ? "bY" : "az");
	return g_string_free(name, FALSE);
}

/* @head, then @n times @before, a name and @after, with @sep between them,
 * and @tail. The names collide, or are ordinary ones. */
G_GNUC_UNUSED static gchar *
pod_test_names(const gchar *head,
               const gchar *before,
               const gchar *after,
               const gchar *sep,
               const gchar *tail,
               guint        n,
               gboolean     collide)
{
	GString *text = g_string_new(head);
	guint    i;

	for (i = 0; i < n; i++)
	{
		g_autofree gchar *name = collide ? pod_test_colliding(i)
			: g_strdup_printf("name%u", i);

		if (i > 0)
			g_string_append(text, sep);
		g_string_append(text, before);
		g_string_append(text, name);
		g_string_append(text, after);
	}
	g_string_append(text, tail);
	return g_string_free(text, FALSE);
}
