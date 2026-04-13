# Makefile - Build rules for the database modules (SQLite + PostgreSQL)
#
# Copyright (C) 2026
# SPDX-License-Identifier: AGPL-3.0-or-later

SQLITE_SO   = $(OUTDIR)/libpod-module-db_sqlite.so
POSTGRES_SO = $(OUTDIR)/libpod-module-db_postgres.so

SQLITE_SOURCES   = base/pod-db-module.c sqlite/pod-sqlite-module.c
POSTGRES_SOURCES = base/pod-db-module.c postgres/pod-postgres-module.c

.PHONY: all
all: $(SQLITE_SO) $(POSTGRES_SO)

$(SQLITE_SO): $(SQLITE_SOURCES)
	$(CC) $(MODULE_CFLAGS) -I$(SRCDIR) -Ibase -Isqlite -shared -fPIC $^ -o $@ $(MODULE_LDFLAGS) -lsqlite3

$(POSTGRES_SO): $(POSTGRES_SOURCES)
	$(CC) $(MODULE_CFLAGS) $$(pkg-config --cflags libpq) -I$(SRCDIR) -Ibase -Ipostgres -shared -fPIC $^ -o $@ $(MODULE_LDFLAGS) $$(pkg-config --libs libpq)
