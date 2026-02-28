# Makefile - Build rules for the MQ module (MQTT backend)
#
# Copyright (C) 2026
# SPDX-License-Identifier: AGPL-3.0-or-later

MODULE_NAME = mq
MODULE_SO = $(OUTDIR)/libpod-module-$(MODULE_NAME).so
SOURCES = base/pod-mq-module.c mqtt/pod-mqtt-broker.c mqtt/pod-mqtt-module.c

.PHONY: all
all: $(MODULE_SO)

$(MODULE_SO): $(SOURCES)
	$(CC) $(MODULE_CFLAGS) -I$(SRCDIR) -Ibase -Imqtt -shared -fPIC $^ -o $@ $(MODULE_LDFLAGS)
