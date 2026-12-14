# A/B Firmware Update Simulator

Build and run with CMake, a C++17 compiler, and OpenSSL 3 development libraries.

```sh
cmake -S . -B build
cmake --build build
./build/firmware_demo
ctest --test-dir build --output-on-failure
```

On a Mac with Homebrew and the Xcode Command Line Tools, install the dependencies
with `brew install cmake openssl@3`. If CMake needs the OpenSSL location,
add `-DOPENSSL_ROOT_DIR="$(brew --prefix openssl@3)"` to the first command.

## Follow one update

1. Slot A starts with signed firmware v1.
2. The updater verifies the signature and version, then writes v2 to slot B.
3. The bootloader verifies slot B and records a trial attempt before booting it.
4. A health confirmation promotes slot B. A reboot before confirmation boots slot A.

Read `Bootloader::install` first, followed by `Bootloader::boot` and
`Bootloader::confirmHealthy`. The scenarios in `main` show how those methods
behave when the update is interrupted or the signature check fails.

The executable generates an Ed25519 key pair for the demo. The bootloader
receives only the public key. Rebooting creates a fresh bootloader object using
the same in-memory flash. A process exit clears the flash. The simulator models
a torn image write and assumes atomic boot metadata commits. Firmware payloads
are sample strings, and the demo explicitly signals a successful health check.
