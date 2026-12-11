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
mkdir -p $BUILD_ROOT
trap 'rm -rf "$BUILD_ROOT"' EXIT

prepare_build_folder() {
    mkdir -p "${BUILD_ROOT:?}/${1:?}"
    pushd "${BUILD_ROOT:?}/${1:?}"
}

cleanup_build_folder() {
    popd
    rm -rf "${BUILD_ROOT:?}/${1:?}"
    ldconfig
}

# Install libmonome
prepare_build_folder "libmonome"
wget https://github.com/monome/libmonome/archive/v$LIBMONOME_VERSION.tar.gz -O libmonome.tar.gz
tar -xvzf libmonome.tar.gz
cd libmonome-$LIBMONOME_VERSION
./waf configure
./waf 
./waf install
cleanup_build_folder "libmonome"

# Install libgpiod
prepare_build_folder "libgpiod"
wget https://mirrors.edge.kernel.org/pub/software/libs/libgpiod/libgpiod-$LIBGPIOD_VERSION.tar.xz
tar -xvf ./libgpiod-$LIBGPIOD_VERSION.tar.xz
cd ./libgpiod-$LIBGPIOD_VERSION/ 
./configure --enable-tools
make 
make install
cleanup_build_folder "libgpiod"

# Install Supercollider and plugins
prepare_build_folder "supercollider"
wget https://github.com/supercollider/supercollider/releases/download/Version-$SUPERCOLLIDER_VERSION/SuperCollider-$SUPERCOLLIDER_VERSION-Source.tar.bz2 -O sc.tar.bz2
git clone --depth=1 --recursive --branch Version-$SUPERCOLLIDER_PLUGINS_VERSION https://github.com/supercollider/sc3-plugins.git
tar xvf sc.tar.bz2
cd SuperCollider-$SUPERCOLLIDER_VERSION-Source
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
    -DSC_PATH=../../SuperCollider-$SUPERCOLLIDER_VERSION-Source \
    -DNATIVE=OFF \
    ..
cmake --build . --config Release -- -j1
cmake --build . --config Release --target install
cleanup_build_folder "supercollider"

# Install nng
prepare_build_folder "nng"
git clone --depth=1 --recursive --branch v$NNG_VERSION https://github.com/nanomsg/nng.git
cd nng
mkdir -p build
cd build
cmake -G Ninja ..
ninja
ninja install
cleanup_build_folder "nng"

