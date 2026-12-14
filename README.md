## Building and Running the Simulator

To get the simulator running, you'll need CMake, a compiler that supports C++17, and the OpenSSL 3 development libraries.

Once everything is installed, open your terminal in the project directory and run these commands:

```bash
cmake -S . -B build
cmake --build build
./build/firmware_demo
ctest --test-dir build --output-on-failure
```

If you're using a Mac, you can install the required dependencies through Homebrew. Just make sure you have the Xcode Command Line Tools installed first.

```bash
brew install cmake openssl@3
```

If CMake has trouble finding OpenSSL, you can specify its location when configuring the project:

```bash
cmake -S . -B build -DOPENSSL_ROOT_DIR="$(brew --prefix openssl@3)"
```

## How the Firmware Update Works

The simulator demonstrates how a device can safely install a firmware update without risking its ability to boot.

Here's what happens during a typical update:

1. **Starting with Slot A:** The device begins with firmware version 1 installed in Slot A. This firmware has already been digitally signed.
2. **Installing the update:** The updater checks the new firmware's signature and version before writing version 2 to Slot B.
3. **Testing the new firmware:** Before starting the updated firmware, the bootloader verifies Slot B and records that it's attempting a trial boot.
4. **Confirming the update:** If the new firmware passes its health check, Slot B becomes the confirmed version. If the device reboots before that confirmation, the bootloader falls back to Slot A.

This approach allows the device to test new firmware while keeping the previous working version available as a backup.

## Understanding the Code

If you're exploring the source code, I recommend starting with `Bootloader::install`. This method handles installing and validating firmware updates.

Next, look at `Bootloader::boot` to understand how the system decides which firmware slot to start.

Finally, review `Bootloader::confirmHealthy`, which handles confirming that the updated firmware is working correctly.

The `main` function includes several scenarios that demonstrate how everything works together. These examples also show what happens when an update is interrupted or a firmware signature fails verification.

## Additional Technical Details

For demonstration purposes, the simulator generates an Ed25519 key pair when it runs. The bootloader only receives the public key, which it uses to verify firmware signatures.

The simulator also recreates the bootloader during a reboot while keeping the same simulated flash memory. This makes it possible to demonstrate how firmware state is preserved across reboots.

However, the flash memory only exists while the program is running. Once the application exits, that data is cleared.

The project also simulates an interrupted firmware write to demonstrate how the update process handles failures. Boot metadata updates are assumed to be atomic, meaning they're treated as complete operations rather than partially written changes.

Since this is a software simulation, the firmware payloads are represented by sample strings instead of actual firmware binaries. Successful health checks are also explicitly triggered by the demo rather than being performed by real hardware.

The overall goal of this project is to demonstrate how **A/B firmware updates, digital signature verification, trial boots, and automatic rollback** work together to make embedded software updates safer and more reliable.
