#!/bin/bash
set -euo pipefail
pushd third_party
echo "Building third-party dependencies..."
./build_thirdparty.sh
popd

if [ $? -ne 0 ]; then
    echo "ThirdParty failed to build!"
    exit 1
fi

echo "Building Open Test Drive Unlimited..."
# OTDU_CMAKE_EXTRA_ARGS is intentionally unquoted (word-split into flags)
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release ${OTDU_CMAKE_EXTRA_ARGS:-}
pushd build
cmake --build . --parallel 12 --config Release --target opentdu opentdu_xboxImporter
popd

if [ $? -ne 0 ]; then
    echo "OpenTDU failed to build!"
    exit 1
fi

exit 0
