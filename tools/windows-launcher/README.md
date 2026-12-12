# Windows x64 launcher

Build with Go 1.22 or later and a POSIX shell. From the source root, build
the Windows release payload with the gasm 0.16.1 SDK and runner:

    GASM_VERSION=0.16.1 tools/fetch-gasm-sdk.sh
    cmake -S . -B build-gasm -DOPENGTA_PLATFORM=gasm -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_TOOLCHAIN_FILE=.deps/gasm-c-sdk/cmake/gasm-toolchain.cmake \
      -DWASI_SDK_PREFIX="$PWD/.deps/wasi-sdk"
    cmake --build build-gasm -j
    GASM_VERSION=0.16.1 tools/fetch-gasm-runner.sh windows-x86_64 .deps/gasm-0.16.1-windows
    mkdir -p tools/windows-launcher/payload
    cp build-gasm/opengta.wasm tools/windows-launcher/payload/
    cp .deps/gasm-0.16.1-windows/gasm-run.exe tools/windows-launcher/payload/

Build the launcher with the version from CMake:

    version=$(sed -n 's/^project(OpenGTA VERSION \([^ ]*\) .*/\1/p' CMakeLists.txt)
    cd tools/windows-launcher
    GOOS=windows GOARCH=amd64 CGO_ENABLED=0 go build -buildvcs=false -trimpath \
      -ldflags="-s -w -X main.releaseVersion=$version" -o OpenGTA.exe .

The loader uses Windows' system XInput 1.4 DLL. It passes one current controller
snapshot to the portable guest through a per-launch file asset. Snapshots are
written only when inputs or connection state change. A missing controller
leaves the runner's ordinary gamepad handling active.
