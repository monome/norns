#!/bin/bash

# Create the 'we' user for the norns system
#
# Intended to be run as root on new OS images or dev containers.
# This script should not depend on being run from inside the norns source tree.
# WARNING: run on a bare desktop at your own risk!

set -euo pipefail

username="we"
replaceuser="pi"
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

# ensure all system groups exist
for g in "${groups[@]}"; do
    groupadd -fr "${g}"
done

set -x

# create the user if it does not exist, replacing replaceuser if it exists
if ! id -u "${username}" >/dev/null 2>&1; then
    if [[ -n "${replaceuser}" ]] && id -u "${replaceuser}" >/dev/null 2>&1; then
        usermod -l "${username}" -d "/home/${username}" -m "${replaceuser}"
        groupmod --new-name "${username}" "${replaceuser}"
    else
        useradd --create-home "${username}"
    fi
fi

usermod --shell /bin/bash -aG "$(IFS=, ; echo "${groups[*]}")" ${username}
echo "${username}:${password}" | chpasswd
