#!/bin/bash

# Install Debian package dependencies for the norns stack
#
# Intended to be run on new OS images or dev containers.
# This script should not depend on being run from inside the norns source tree.
# WARNING: run on a bare desktop at your own risk!

set -euo pipefail

# Patch package sources on EOL'd bullseye
. /etc/os-release
if [ "$VERSION_CODENAME" = "bullseye" ]; then
    rm /etc/apt/sources.list;
    echo 'deb [trusted=yes] http://raspbian.raspberrypi.org/raspbian/ bullseye main contrib non-free rpi' > /etc/apt/sources.list;
fi

packages=(
    bc
    build-essential
    cmake
    curl
    g++
    gcc
    git
    i2c-tools
    libasound2-dev
    libavahi-client-dev
    libavahi-compat-libdnssd-dev
    libboost-dev
    libc6-dev
    libcairo2-dev
    libevdev-dev
    libfftw3-dev
    libjack-dev
    liblo-dev
    lua5.3
    liblua5.3-dev
    libnanomsg-dev
    libncurses5-dev
    libncursesw5-dev
    libreadline-dev
    libsamplerate0-dev
    libsndfile1-dev
    libudev-dev
    libxt-dev
    make
    python-is-python3
    python3-dev
    python3-pip
    python3-setuptools
    python3-wheel
    vim
    wget
    sudo
    ninja-build
)

packages_no_install_recommends=(
    dnsmasq-base
    jackd2
    ladspalist
    libjack-jackd2-dev
    network-manager
    samba
)

set -x

apt-get update -yq
apt-get install -y "${packages[@]}"
apt-get install --no-install-recommends -y "${packages_no_install_recommends[@]}"
