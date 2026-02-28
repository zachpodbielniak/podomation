/*
 * pod-version.c - Version function implementation
 *
 * Copyright (C) 2026  Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of libpodomation.
 */

#include "podomation.h"

const gchar *
pod_get_version(void)
{
    return POD_VERSION_STRING;
}
