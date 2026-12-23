#!/bin/bash

# Build and install the from-source dependencies for the norns stack
#
# Intended to be run on new OS images or dev containers. 
# This script should not depend on being run from inside the norns source tree.
# WARNING: run on a bare desktop at your own risk!

set -euo pipefail

LIBMONOME_VERSION=1.4.9
LIBGPIOD_VERSION=1.6.4
SUPERCOLLIDER_VERSION=3.13.0
SUPERCOLLIDER_PLUGINS_VERSION=3.13.0
NNG_VERSION=1.11

BUILD_ROOT=$(mktemp -d)/norns-dependencies-build
mkdir -p "$BUILD_ROOT"
trap 'rm -rf "$BUILD_ROOT"' EXIT

prepare_build_folder() {
    { set +x; } 2>/dev/null
    local folderpath="${BUILD_ROOT:?}/${1:?}"
    set -x
    mkdir -p "$folderpath"
    pushd "$folderpath"
}

cleanup_build_folder() {
    { set +x; } 2>/dev/null
    local folderpath="${BUILD_ROOT:?}/${1:?}"
    set -x
    popd
    rm -rf "$folderpath"
    ldconfig
}

download() {
    { set +x; } 2>/dev/null
    local url="$1"
    local output_file="$2"
    local curl_args=(
        --silent --show-error        # disable progress bar
        --fail                       # don't save HTTP failure as output
        -L                           # follow redirects
        -4                           # GitHub appears to have intermittent IPv6 routing problems, so force IPv4
        --retry-all-errors           # retry network connection errors, not just response errors
        --retry 10
        --retry-delay 2
        --connect-timeout 30.0
        --max-time 300.0
        -o "$output_file"
        "$url"
    )
    set -x
    curl "${curl_args[@]}"
}

clone_repo_branch() {
    { set +x; } 2>/dev/null
    local repo_url="$1"
    local branch="$2"
    set -x
    git clone --depth=1 --recursive --branch "$branch" "$repo_url"
}

set -x

# Install libmonome
prepare_build_folder "libmonome"
download https://github.com/monome/libmonome/archive/v${LIBMONOME_VERSION}.tar.gz libmonome.tar.gz
tar -xvzf libmonome.tar.gz
cd libmonome-${LIBMONOME_VERSION}
./waf configure
./waf 
./waf install
cleanup_build_folder "libmonome"

# Install libgpiod
prepare_build_folder "libgpiod"
download https://cdn.kernel.org/pub/software/libs/libgpiod/libgpiod-${LIBGPIOD_VERSION}.tar.xz libgpiod.tar.xz
tar -xvf libgpiod.tar.xz
cd libgpiod-${LIBGPIOD_VERSION}
./configure --enable-tools
make 
make install
cleanup_build_folder "libgpiod"

# Install Supercollider and plugins
prepare_build_folder "supercollider"
download https://github.com/supercollider/supercollider/releases/download/Version-${SUPERCOLLIDER_VERSION}/SuperCollider-${SUPERCOLLIDER_VERSION}-Source.tar.bz2 sc.tar.bz2
clone_repo_branch https://github.com/supercollider/sc3-plugins.git Version-${SUPERCOLLIDER_PLUGINS_VERSION}
tar xvf sc.tar.bz2
cd SuperCollider-${SUPERCOLLIDER_VERSION}-Source
mkdir -p build
cd build
cmake \
    -DCMAKE_BUILD_TYPE="Release" \
    -DBUILD_TESTING=OFF \
    -DENABLE_TESTSUITE=OFF \
    -DNATIVE=OFF \
    -DINSTALL_HELP=OFF \
    -DSC_IDE=OFF \
    -DSC_QT=OFF \
    -DSC_ED=OFF \
    -DSC_EL=OFF \
    -DSUPERNOVA=OFF \
    -DSC_VIM=OFF \
    ..
make -j1
make install

cd ../../sc3-plugins
mkdir -p build 
cd build
cmake \
    -DSC_PATH=../../SuperCollider-${SUPERCOLLIDER_VERSION}-Source \
    -DNATIVE=OFF \
    ..
cmake --build . --config Release -- -j1
cmake --build . --config Release --target install
cleanup_build_folder "supercollider"

# Install nng
prepare_build_folder "nng"
clone_repo_branch https://github.com/nanomsg/nng.git v${NNG_VERSION}
cd nng
mkdir -p build
cd build
cmake -G Ninja ..
ninja
ninja install
cleanup_build_folder "nng"

