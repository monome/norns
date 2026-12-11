ARG DEBIAN_DIST_NAME=bullseye
ARG DEBIAN_IMAGE_REPO=dtcooper/raspberrypi-os
ARG BASE_IMAGE=$DEBIAN_IMAGE_REPO:$DEBIAN_DIST_NAME
ARG PLATFORM=linux/arm/v7

FROM --platform=$PLATFORM $BASE_IMAGE AS pios_builder
LABEL org.opencontainers.image.source=https://github.com/monome/norns

# norns-ci container definition
#
# This container is focused on creating an accurate build environment for CI. It does
# not attempt to add any extra bits to make the container a usable way for a desktop
# user to interact with a running virtual norns environment in realtime. Emulating ARM
# on x86, or even 32-bit ARMv7 on ARM64/aarch64, can be much slower (10-20x) than
# running directly on the host architecture.
#
# To build norns in a local armv7 container using a macOS or Windows machine with
# Docker Desktop installed, run the following commands from the norns repo root folder.
#
#    % docker build -t norns-ci .
#    % docker run -v $(pwd):/norns-build --platform linux/arm/v7 -t norns-ci
#
# The norns-ci docker image is also published to the GitHub container registry. You can
# use the registry image directly to skip the container build step:
#
#    % docker run -v $(pwd):/norns-build --platform linux/arm/v7 -t ghcr.io/monome/norns-ci-bullseye:latest
#
# You can also specify the registry as a cache source when building the container locally.
#
#    % docker build -t norns-ci . --cache-from ghcr.io/monome/norns-ci-bullseye:latest
#
# Building the container on a different architecture than the target platform may require
# additional steps to set up Buildx and QEMU, see:
#    https://docs.docker.com/build/building/multi-platform/#install-qemu-manually
#
# The initial version of this Dockerfile was derived from the instructions at
#    https://github.com/monome/norns-image/blob/main/build-dev-image.md
# and the earlier Dockerfiles at
#    https://github.com/schollz/norns-desktop
#    https://github.com/winder/norns-dev
#    https://github.com/samdoshi/norns-dev
#

ENV LANG=C.UTF-8 \
    DEBIAN_FRONTEND=noninteractive

# Run external scripts with a bind mount so any changes to the script invalidate the container layer
RUN --mount=type=bind,source=image/scripts/install-packages.sh,target=/tmp/install-packages.sh \
    bash /tmp/install-packages.sh
RUN --mount=type=bind,source=image/scripts/build-dependencies.sh,target=/tmp/build-dependencies.sh \
    bash /tmp/build-dependencies.sh
RUN --mount=type=bind,source=image/scripts/create-user.sh,target=/tmp/create-user.sh \
    bash /tmp/create-user.sh

# Support running the container with -i
ENV DEBIAN_FRONTEND=readline

# Suppress git errors due to ownership across host/container userids
RUN git config --global --add safe.directory /norns-build

USER we

WORKDIR /norns-build
ENTRYPOINT ["/bin/sh", "-c"]
CMD ["./waf configure --release && ./waf build --release"]
