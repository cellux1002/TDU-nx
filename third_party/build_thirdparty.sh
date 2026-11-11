#!/bin/bash
set -euo pipefail

# Optional argument: Apple cross-compilation SDK (iphoneos / iphonesimulator).
apple_sdk="${1:-}"
if [ -n "${apple_sdk}" ]; then
    deployment_target="${OTDU_IOS_DEPLOYMENT_TARGET:-16.0}"
    cross_args=(-DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_SYSROOT="${apple_sdk}" -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET="${deployment_target}")

    echo "Building libbinkdec (${apple_sdk})..."
    pushd libbinkdec
    working_dir=$(pwd)
    cmake . -DBUILD_SHARED=0 -DCREATE_INSTALL=0 -B "build_${apple_sdk}" "${cross_args[@]}" -DCMAKE_ARCHIVE_OUTPUT_DIRECTORY="${working_dir}/lib/${apple_sdk}" -DCMAKE_BUILD_TYPE=Release
    cmake --build "build_${apple_sdk}"
    popd

    echo "Building zlib (${apple_sdk})..."
    pushd zlib
    working_dir=$(pwd)
    cmake -S . -DZLIB_BUILD_SHARED=0 -DZLIB_BUILD_TESTING=0 -DZLIB_BUILD_MINIZIP=0 -DZLIB_INSTALL=0 -B "build_${apple_sdk}" "${cross_args[@]}" -DCMAKE_ARCHIVE_OUTPUT_DIRECTORY="${working_dir}/lib/${apple_sdk}" -DCMAKE_BUILD_TYPE=Release
    cmake --build "build_${apple_sdk}"
    popd

    exit 0
fi

echo "Building Cityhash..."
pushd cityhash
./configure
popd

echo "Building libbinkdec..."
pushd libbinkdec
working_dir=$(pwd)
cmake . -DBUILD_SHARED=0 -B build -DCMAKE_LIBRARY_OUTPUT_DIRECTORY="${working_dir}/lib" -DCMAKE_ARCHIVE_OUTPUT_DIRECTORY="${working_dir}/lib" -DCMAKE_BUILD_TYPE=Release
cd build
cmake --build .
popd

echo "Building zlib..."
pushd zlib
working_dir=$(pwd)
cmake -S . -DZLIB_BUILD_SHARED=0 -DZLIB_BUILD_TESTING=0 -DZLIB_BUILD_MINIZIP=0 -B build -DCMAKE_ARCHIVE_OUTPUT_DIRECTORY="${working_dir}/lib" -DCMAKE_LIBRARY_OUTPUT_DIRECTORY="{working_dir}/lib" -DCMAKE_BUILD_TYPE=Release
cd build
cmake --build .
popd

if [ $? -ne 0 ]; then
    echo "ThirdParty deps failed to build!"
    exit 1
fi

exit 0
