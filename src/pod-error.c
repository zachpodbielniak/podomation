/*
 * pod-error.c - Error domain registration for libpodomation
 *
 * Copyright (C) 2026
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#include "podomation.h"

/**
 * pod_error_quark:
 *
 * Gets the error quark for the libpodomation error domain.
 *
 * Returns: the #GQuark for the POD_ERROR domain
 */
GQuark
pod_error_quark(void)
{
    return g_quark_from_static_string("pod-error-quark");
}
