@echo off

pushd "third_party"
echo Building third-party dependencies...
call build_thirdparty.bat %1
popd

IF %ERRORLEVEL% NEQ 0 (
    echo "ThirdParty failed to build!"
    exit /b 1
)

echo Building Open Test Drive Unlimited...
IF "%~2"=="Win7" (
    cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -A %1 -DOTDU_TARGET_WIN7=ON %OTDU_CMAKE_EXTRA_ARGS%
) ELSE (
    cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -A %1 %OTDU_CMAKE_EXTRA_ARGS%
)

pushd "build"
cmake --build . --parallel --config Release --target opentdu opentdu_xboxImporter
popd

IF %ERRORLEVEL% NEQ 0 (
    echo "OpenTDU failed to build!"
    exit /b 1
)

exit /b 0
