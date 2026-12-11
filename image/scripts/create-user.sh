#!/bin/bash

# Create the 'we' user for the norns system
#
# Intended to be run on new OS images or dev containers.
# This script should not depend on being run from inside the norns source tree.
# WARNING: run on a bare desktop at your own risk!

set -euo pipefail

useradd --create-home we
usermod -aG sudo we
echo 'we:sleep' | chpasswd
