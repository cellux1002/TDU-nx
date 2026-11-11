#!/bin/bash
# Usage: ./build_ios.sh [device|simulator]
set -euo pipefail

target="${1:-device}"
case "${target}" in
    device)    apple_sdk="iphoneos" ;;
    simulator) apple_sdk="iphonesimulator" ;;
    *) echo "Unknown target '${target}' (expected 'device' or 'simulator')"; exit 1 ;;
esac

if ! xcrun --sdk "${apple_sdk}" --show-sdk-path > /dev/null 2>&1; then
    xcode_app=$(ls -d /Applications/Xcode*.app 2>/dev/null | sort -V | tail -1 || true)
    if [ -z "${xcode_app}" ]; then
        echo "No Xcode installation providing the '${apple_sdk}' SDK was found!"
        exit 1
    fi
    export DEVELOPER_DIR="${xcode_app}/Contents/Developer"
    echo "Using ${DEVELOPER_DIR}"
fi

if [ -z "${VULKAN_SDK:-}" ]; then
    vulkan_sdk_root=$(ls -d "${HOME}"/VulkanSDK/*/ 2>/dev/null | grep -E '/[0-9.]+/$' | sort -V | tail -1 || true)
    if [ -z "${vulkan_sdk_root}" ]; then
        echo "VULKAN_SDK is not set and no SDK was found in ~/VulkanSDK!"
        exit 1
    fi
    export VULKAN_SDK="${vulkan_sdk_root%/}/macOS"
fi

deployment_target="${OTDU_IOS_DEPLOYMENT_TARGET:-16.0}"
export OTDU_IOS_DEPLOYMENT_TARGET="${deployment_target}"

for host_tool in opentdu_shaderpacker_darwin opentdu_modpacker_darwin; do
    if [ ! -x "build/bin/${host_tool}" ]; then
        echo "Building host tools..."
        cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
        cmake --build build --parallel 12 --config Release --target opentdu_shaderPacker opentdu_modPacker
        break
    fi
done

echo "Building third-party dependencies (${apple_sdk})..."
pushd third_party
./build_thirdparty.sh "${apple_sdk}"
popd

echo "Building Open Test Drive Unlimited (${apple_sdk})..."
cmake -S . -B "build/${apple_sdk}" -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_SYSROOT="${apple_sdk}" \
      -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET="${deployment_target}" \
      -DOTDU_APPLE_CODESIGN_IDENTITY="${OTDU_IOS_CODESIGN_IDENTITY:--}" \
      -DOTDU_APPLE_PROVISIONING_PROFILE="${OTDU_IOS_PROVISIONING_PROFILE:-}" \
      -DOTDU_APPLE_BUNDLE_ID="${OTDU_IOS_BUNDLE_ID:-org.opentdu.OpenTDU}"
cmake --build "build/${apple_sdk}" --parallel 12 --config Release --target opentdu

if [ "${apple_sdk}" = "iphoneos" ]; then
    echo "Packaging OpenTDU.ipa..."
    bin_folder="build/bin_${apple_sdk}"
    rm -rf "${bin_folder}/Payload" "${bin_folder}/OpenTDU.ipa"
    mkdir -p "${bin_folder}/Payload"
    ditto "${bin_folder}/OpenTDU.app" "${bin_folder}/Payload/OpenTDU.app"
    (cd "${bin_folder}" && zip -qry OpenTDU.ipa Payload)
    rm -rf "${bin_folder}/Payload"
fi

exit 0
