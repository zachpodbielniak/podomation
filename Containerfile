# Containerfile - Multi-stage build for podomation
#
# Copyright (C) 2026
# SPDX-License-Identifier: AGPL-3.0-or-later
#
# Image: quay.io/zachpodbielniak/podomation
#
# Build:
#   buildah bud -t podomation .
#
# Run:
#   podman run -v ./config.yaml:/etc/podomation/config.yaml:ro podomation
#   podman run -v ./pods/:/etc/podomation/pods.d/:ro podomation
#
# See container/README.md for full volume mapping and configuration docs.

# ---------------------------------------------------------------------------
# Stage 1: Builder — compile podomation and all modules
# ---------------------------------------------------------------------------
ARG BASE_IMAGE=registry.fedoraproject.org/fedora-minimal
ARG BASE_IMAGE_VERSION=43
FROM ${BASE_IMAGE}:${BASE_IMAGE_VERSION} AS builder

# Install build toolchain + dev libraries. libgudev-devel is required
# because gudev-1.0 is in PKG_DEPS: a missing .pc empties every CFLAG.
# libxml2-devel is required by bundled ai-glib (libxml-2.0).
RUN microdnf install -y --nodocs --setopt=install_weak_deps=0 \
        gcc \
        make \
        pkg-config \
        git \
        glib2-devel \
        libsoup3-devel \
        json-glib-devel \
        libetpan-devel \
        libyaml-devel \
        libgudev-devel \
        libxml2-devel \
        sqlite-devel \
        libpq-devel \
        libssh2-devel \
        libdex-devel \
        systemd-devel \
        libvirt-devel \
        readline-devel \
    && microdnf clean all

WORKDIR /build

# Copy source tree (respects .containerignore)
COPY . .

# Build release binaries, library, and all modules
RUN make -j"$(nproc)" all \
    && make DESTDIR=/install PREFIX=/usr install

# ---------------------------------------------------------------------------
# Stage 2: Runtime — minimal image with only what's needed to run
# ---------------------------------------------------------------------------
ARG BASE_IMAGE=registry.fedoraproject.org/fedora-minimal
ARG BASE_IMAGE_VERSION=43
FROM ${BASE_IMAGE}:${BASE_IMAGE_VERSION}

LABEL org.opencontainers.image.title="podomation" \
      org.opencontainers.image.description="Modular event-driven automation engine" \
      org.opencontainers.image.source="https://quay.io/zachpodbielniak/podomation" \
      org.opencontainers.image.licenses="AGPL-3.0-or-later" \
      org.opencontainers.image.vendor="Zach Podbielniak"

# Install only runtime libraries (no -devel, no compilers)
RUN microdnf install -y --nodocs --setopt=install_weak_deps=0 \
        glib2 \
        libsoup3 \
        json-glib \
        libetpan \
        libyaml \
        libgudev \
        libxml2 \
        sqlite-libs \
        libpq \
        libssh2 \
        libdex \
        systemd-libs \
        libvirt-libs \
        readline \
    && microdnf clean all

# Copy built artifacts from builder
COPY --from=builder /install/usr/bin/podomation /usr/bin/podomation
COPY --from=builder /install/usr/lib64/libpodomation-1.0.so* /usr/lib64/
COPY --from=builder /install/usr/lib64/podomation/ /usr/lib64/podomation/

# Set up soname symlinks and create config/data directories
RUN cd /usr/lib64 \
    && ln -sf libpodomation-1.0.so.1.0.0 libpodomation-1.0.so.1 \
    && ln -sf libpodomation-1.0.so.1 libpodomation-1.0.so \
    && ldconfig \
    && mkdir -p /etc/podomation \
               /etc/podomation/pods.d \
               /var/lib/podomation \
               /var/log/podomation

# Copy default config into the image (overridable via volume mount)
COPY data/default-config.yaml /etc/podomation/config.yaml

# Volume mount points:
#   /etc/podomation/          - Configuration directory
#   /etc/podomation/config.yaml - Main config file
#   /etc/podomation/pods.d/   - Drop-in pod definition files
#   /var/lib/podomation/      - Persistent state (state.json, SQLite DBs)
#   /var/log/podomation/      - Log output directory
VOLUME ["/etc/podomation", "/var/lib/podomation", "/var/log/podomation"]

# Default HTTP port (configurable via config)
EXPOSE 8080

ENTRYPOINT ["podomation"]
CMD ["--config", "/etc/podomation/config.yaml"]
