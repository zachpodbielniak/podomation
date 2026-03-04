# Makefile - Build rules for the MQ module family
#
# Copyright (C) 2026
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# Builds three separate .so files:
#   libpod-module-mq_mqtt.so   - MQTT backend
#   libpod-module-mq_fifo.so   - Unix FIFO backend
#   libpod-module-mq_mqueue.so - POSIX mqueue backend

BASE_SRC = base/pod-mq-module.c

MQTT_SO   = $(OUTDIR)/libpod-module-mq_mqtt.so
FIFO_SO   = $(OUTDIR)/libpod-module-mq_fifo.so
MQUEUE_SO = $(OUTDIR)/libpod-module-mq_mqueue.so

MQTT_SRC   = $(BASE_SRC) mqtt/pod-mqtt-broker.c mqtt/pod-mqtt-module.c
FIFO_SRC   = $(BASE_SRC) fifo/pod-fifo-broker.c fifo/pod-fifo-module.c
MQUEUE_SRC = $(BASE_SRC) mqueue/pod-mqueue-broker.c mqueue/pod-mqueue-module.c

.PHONY: all
all: $(MQTT_SO) $(FIFO_SO) $(MQUEUE_SO)

$(MQTT_SO): $(MQTT_SRC)
	$(CC) $(MODULE_CFLAGS) -I$(SRCDIR) -Ibase -Imqtt -shared -fPIC $^ -o $@ $(MODULE_LDFLAGS)

$(FIFO_SO): $(FIFO_SRC)
	$(CC) $(MODULE_CFLAGS) -I$(SRCDIR) -Ibase -Ififo -shared -fPIC $^ -o $@ $(MODULE_LDFLAGS)

$(MQUEUE_SO): $(MQUEUE_SRC)
	$(CC) $(MODULE_CFLAGS) -I$(SRCDIR) -Ibase -Imqueue -shared -fPIC $^ -o $@ $(MODULE_LDFLAGS) -lrt
