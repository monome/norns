#!/bin/bash

# Create the 'we' user for the norns system
#
# Intended to be run on new OS images or dev containers.
# This script should not depend on being run from inside the norns source tree.
# WARNING: run on a bare desktop at your own risk!

set -euo pipefail

username="we"
password="sleep"
groups=(
    adm
    dialout
    cdrom
    sudo
    audio
    video
    plugdev
    games
    users
    input
    render
    netdev
    spi
    i2c
    gpio
)

set -x

# ensure all system groups exist
for g in "${groups[@]}"; do
    groupadd -fr "${g}"
done

useradd --create-home ${username}
usermod -aG "$(IFS=, ; echo "${groups[*]}")" ${username}
echo "${username}:${password}" | chpasswd
