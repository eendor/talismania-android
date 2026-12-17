# Talismania Deluxe for Android

A standalone Android port of Talismania Deluxe, built by statically recompiling the original x86 game code to C and compiling it with the Android NDK for both arm64-v8a and armeabi-v7a. The game renders through DirectDraw/Direct3D, which the port runs on Vulkan.

## Install

| Game | Download | Package |
| --- | --- | --- |
| Talismania Deluxe v1.0.2 | [Download APK](https://github.com/eendor/talismania-android/releases/download/v1.0.2/TalismaniaDeluxe-arm.apk) | `org.popcap.talismania.recomp` |

Requires Android 8.0 or later with Vulkan 1.0 support. One APK contains both 64-bit (arm64-v8a) and 32-bit (armeabi-v7a) code. Open the downloaded APK on the phone and follow Android's installation prompts. This is a debug-signed build.

**Already have an earlier copy?** Install the APK over the existing app and choose **Update**. Uninstalling removes local saves.

[v1.0.2 release notes](https://github.com/eendor/talismania-android/releases/tag/v1.0.2) · [SHA-256 checksum](https://github.com/eendor/talismania-android/releases/download/v1.0.2/SHA256SUMS.txt)

Touch works like the mouse: tap to click and drag to move; a second finger gives a right click. The on-screen keyboard opens by itself when the game asks for a player name. While the keyboard is open the picture slides up so the text box stays visible. No mouse pointer is drawn.

## Current status

Tested on an arm64 phone with a Mali-G76 GPU: start-up, menus, name entry, gameplay, music and sound effects worked. The 32-bit (armeabi-v7a) build has not been tested on a device yet. v1.0.2 smooths fullscreen scaling, removes redundant waits between drawing and presentation, and uses direct copying for large uncompressed first-launch files. The first launch still prepares game data and can take longer than later launches. Progress is stored locally.

If the game closes unexpectedly, [report the issue](https://github.com/eendor/talismania-android/issues/new) with the app version, phone model, Android version and the last screen you saw.

## Build

The scripts run in Git Bash on Windows. You need Python 3.11 or newer, a JDK (set `JAVA_HOME`), Android SDK platform 35 with build tools 35.0.0 (set `ANDROID_HOME`) and NDK r28c (set `ANDROID_NDK_HOME`).

Clone this repository, then extract [Talismania-build-inputs.zip](https://github.com/eendor/talismania-android/releases/download/v1.0.1/Talismania-build-inputs.zip) into the repository root. It supplies the game's data folder under `game/`, the unwrapped game executable and its IDA export under `work/talismania/`, so builds do not need IDA.

```bash
python -m pip install capstone==5.0.9 pefile==2024.8.26 Pillow==11.3.0
VERSION_NAME=1.0.2 VERSION_CODE=3 ./build.sh
```

`build.sh` translates the executable to C (`tools/prepare.sh`), compiles both ABIs in parallel (`tools/colab_build.sh`) and packages and signs `TalismaniaDeluxe-arm.apk` with the local Android debug keystore (`tools/package.sh`). A build signed with a different key cannot update a release installation in place.

Creating a new export from the executable requires IDA and its Python integration (`tools/recomp_export.py`, `tools/orphan_pass.sh`).

## Project files

- `android` contains the native activity: touch input, the automatic on-screen keyboard and audio/video start-up.
- `recomp` contains the x86-to-C translator, the Win32 compatibility layer, the Vulkan renderer and the audio runtime.
- `tools` contains the build, packaging, export and device test scripts.
- `work/talismania` holds this game's translation settings: extra function entries, the text-box hooks that open the keyboard and code the port skips.
- `third_party` contains libopenmpt and its license notice.

The game and its artwork belong to their respective owners. This is an unofficial port, published with the owners' permission.
