# Halo4iOS

**Halo 4 for Xbox 360, statically recompiled to native ARM64 for iOS with direct Metal rendering.**

ReXGlue translates the game's executable. The app reads everything else from the player's own disc image. This repository contains the build scripts, host code and patches. Keep the image, generated sources, compiled app, signing material and shader recordings private.

## Contents

[Status](#status) · [How it works](#how-it-works) · [What you need](#what-you-need) · [Build](#build) · [Install and run](#install-and-run) · [Controls](#controls-hud-and-settings) · [Performance](#performance) · [Technical notes](#technical-notes) · [Repository layout](#repository-layout) · [License](#license)

## Status

Work on this port has stopped and it is unfinished. It has been tested on a Mac only. The app builds for iOS and installs on an iPhone, but it has not been played there.

On a Mac these parts were opened:

- **Campaign:** a test command opened all 77 start points of the missions, from the prologue to the epilogue, and a script played each for about 20 seconds.
- **Infinity:** with the second disc's packages installed, the opening film, the Spartan hub, and a custom game of Capture the Flag on Haven.

### Known problems

- **Crash when Infinity is opened.** With the second disc's packages installed, the film that plays when Infinity is chosen sometimes ends the game. Picture data lands in memory that the film's sound decoder uses. It happened in three of the starts on a Mac, and others went through. The cause is not known. The campaign plays without the packages, and the crash has not been seen there.
- **Pauses when new effects appear.** Infinity's maps have not been recorded, so their shaders are built during play.

Matchmaking and other online features need Xbox Live and are not available. No mission was played from start to finish. Spartan Ops, Forge and Theater were seen in the menu and not opened.

## How it works

```mermaid
flowchart LR
  D[Disc image] --> V[Verify and stage]
  V --> X[default.xex]
  X --> R[ReXGlue] --> C[C++] --> A[ARM64 app]
  D --> A
  A --> M[XeniOS Metal renderer]
```

| Component | Role |
| --- | --- |
| CPU | ReXGlue 0.13.1 translates PowerPC functions ahead of time |
| GPU | The Metal driver translates Xbox 360 shaders and records pipelines |
| System | The patched runtime handles guest memory, files and input. RemoteIO plays sound on iOS |

## What you need

Use an Apple Silicon Mac with Xcode, the iPhoneOS SDK, CMake 3.25 or later, Ninja, Python 3, the ReXGlue 0.13.1 ARM64 SDK, MoltenVK and a Release Ninja build of XeniOS. The Metal driver requires iOS 26 or later. Use your own development signing identity and provisioning profile.

### Verified disc revision

| Title ID | Media ID | Version | Disc |
| --- | --- | --- | --- |
| 4D530919 | 1C9D20BC | 0.0.0.15 | 1 of 2, the game |
| 4D530919 | 761B5A0A | 0.0.0.17 | 2 of 2, the install disc |

[disc-manifest.json](disc-manifest.json) pins the hash of the first disc's executable. The second disc is only needed for Infinity.

## Build

Run from the project root. Use a private working directory under `local/`.

### 1. Translate the game code

```sh
iso='/path/to/Halo 4.iso'
rexglue_sdk='/path/to/extracted/rexglue-sdk'
python3 stage.py "$iso"
(cd local && "$rexglue_sdk/bin/rexglue" codegen halo4_manifest.toml)
```

`stage.py` verifies the disc and extracts the executable. Codegen translates about 74,400 functions.

For Infinity, copy the two packages off the second disc:

```sh
python3 tools/extract_install_content.py '/path/to/Halo 4 Disc 2.iso' local/hd
```

### 2. Build the iOS runtime

The released ReXGlue 0.13.1 libraries target macOS, so the runtime is built from source with the [runtime patches](runtime-patches) applied. Set `moltenvk_ios` to the full path of `static/MoltenVK.xcframework/ios-arm64/libMoltenVK.a` in the MoltenVK package.

```sh
git clone --branch v0.13.1 --recurse-submodules \
  https://github.com/rexglue/rexglue-sdk.git local/rexglue-source
for patch in runtime-patches/*.patch; do
  git -C local/rexglue-source apply "$PWD/$patch" || exit 1
done
moltenvk_ios='/path/to/ios-arm64/libMoltenVK.a'
ios_sdk=$(xcrun --sdk iphoneos --show-sdk-path)
cmake -S local/rexglue-source -B local/rexglue-source/out/build/ios-arm64 -G Ninja \
  -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_SYSROOT=iphoneos \
  -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=18.0 \
  -DCMAKE_TRY_COMPILE_TARGET_TYPE=STATIC_LIBRARY -DCMAKE_MACOSX_BUNDLE=OFF \
  -DCMAKE_BUILD_TYPE=Release -DREXGLUE_BUILD_TESTS=OFF -DREXGLUE_ENABLE_TRACY=OFF \
  -DIconv_IS_BUILT_IN=OFF -DIconv_LIBRARY="$ios_sdk/usr/lib/libiconv.tbd" \
  -DREXGLUE_IOS_MOLTENVK_LIBRARY="$moltenvk_ios"
cmake --build local/rexglue-source/out/build/ios-arm64 --parallel 8 --target \
  rexapp rexxam rexxbdm rexfilesystem rexapu rexhid rexui rexgpu-xenos-vulkan \
  rexapu-sdl3 rexhid-sdl3 rexui-sdl3
```

The app expects the finished `.dylib` files in `local/rexglue-source/out/ios-arm64`.

### 3. Build the Metal driver

Build XeniOS for iOS first. The driver applies the [renderer patches](metal-driver/patches) to local copies of the affected source files. When Xcode has replaced the SDK version the XeniOS build was configured with, the scripts use the installed SDK.

```sh
XENIOS_SOURCE='/path/to/XeniOS' \
XENIOS_BUILD='/path/to/XeniOS/ios-release-build' \
REXGLUE_SDK="$rexglue_sdk" \
  metal-driver/build-ios.sh
```

The result is `local/xenios-gpu/ios/librexgpu-xenos-metal.dylib`.

### 4. Build the app

```sh
cmake -S ios-app -B local/build-ios -G Ninja \
  -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_SYSROOT=iphoneos \
  -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=18.0 \
  -DCMAKE_BUILD_TYPE=Release -DREXGLUE_RECOMP_OPTIMIZATION=O1 \
  -DREXGLUE_SDK="$rexglue_sdk" -DREXGLUE_IOS_SOURCE="$PWD/local/rexglue-source" \
  -DHALO4_METAL_DRIVER="$PWD/local/xenios-gpu/ios/librexgpu-xenos-metal.dylib"
cmake --build local/build-ios --parallel 8
```

Place your own recorded `4D530919.xsh` and `4D530919.metal.xpso` in `local/shader-store/` before configuring to bundle them. `tools/general_shader_store.py` reduces a recording to the pipelines a first launch needs. Without recordings the app builds each pipeline on first use. See [Shader compilation](#shader-compilation).

### Windowed macOS build for testing

Build XeniOS for macOS with Ninja and LTO disabled. Set `XENIOS_SOURCE` and `XENIOS_BUILD` to the source and Mac build directories, respectively.

```sh
REXGLUE_SDK="$rexglue_sdk" sh metal-driver/build-mac.sh
cmake -S local -B local/build-mac -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_OSX_ARCHITECTURES=arm64 -DREXGLUE_RECOMP_OPTIMIZATION=O1 \
  -Drexglue_DIR="$rexglue_sdk/lib/cmake/rexglue"
cmake --build local/build-mac --parallel 8
cp local/xenios-gpu/librexgpu-xenos-metal.dylib local/build-mac/
local/build-mac/halo4 --app.root="$PWD/local/mac-run" --title.game_root="$iso" \
  --gpu.driver=metal --apu.mute=true --ui.fullscreen=false --hid.shared_pads=true \
  --kernel.headless=true
```

`HALO4_INPUT=<file>` attaches a scripted gamepad that plays the commands written to that file ([input_script.cpp](mac-app/input_script.cpp)). Once a campaign mission has been started from the menus, a line `cmd map <name> <id> <start> <zone set>` opens any map at one of its start points ([test_commands.cpp](mac-app/test_commands.cpp)).

## Install and run

Sign the libraries in `local/build-ios/halo4.app/Frameworks` first. Embed a development profile for `org.halo4recomp.ios` and sign the app with matching entitlements. Install the signed app on the provisioned device. Use Finder file sharing to put the disc image and the packages in the app's Documents folder, with exactly these names:

| File | Size |
| --- | --- |
| `Halo 4.iso` | 8.7 GB |
| `6EA75209998E503CD58BDF9618ED283156A2D8EE4D` (War Games, optional) | 2.0 GB |
| `E25A9996DBF25D25C7C6235FFD30BAF4E5D543044D` (Spartan Ops Season 1.0, optional) | 1.5 GB |

The packages are read where they are and not unpacked. The game keeps its preferences, checkpoints and saved games in `Documents/utility`.

## Controls, HUD and settings

Use a gamepad or the touch controls. The overlay includes a movable control layout, Fit and Fill modes, frame rate, memory and thermal status.

In Settings, **Background shader compilation** takes effect after fully closing and reopening the game. It defaults to off. Turning it on can reduce pauses when new effects appear, but some draws still have to wait and effects can briefly look wrong. Both modes prebuild recorded pipelines at launch.

## Performance

Measured on an Apple Silicon Mac that was building and running other games at the same time. Each window is 300 frames.

| Part | Result |
| --- | --- |
| Campaign, windows without new shaders | 29.4 to 30.3 FPS |
| Memory | 2.1 to 2.9 GB |

The campaign runs at 30 FPS.

## Technical notes

The [manifest](halo4_manifest.toml) maps the register save and restore routines (`setjmp` at `0x8328A270`, `longjmp` at `0x82B36EA0`), replaces the five fiber routines, completes one jump table and translates `vexptefp` exactly. [game_fixes.cpp](game_fixes.cpp) holds the hooks into the game's code.

### The console's scratch drives

Halo 4 keeps preferences, checkpoints and saved games on the hard disk partitions `cache0:` and `cache1:`, which it formats and mounts through the disk driver. The runtime has no such driver, so the port gives the game two folders ([utility_drives.h](utility_drives.h)).

### A picture that stood still for good

Before it starts a frame, the game waits for the one before, but only for one second. A console frame never takes that long. Here one does while many new shaders are built. The game then went on, reused entries of its ring of eight frames that were still in use, and retired a frame twice, after which the GPU waited for a ticket that never came. The wait now lasts until the frame is done.

### A list of replaced objects that ran full

When scenery breaks, the game keeps the replaced objects in a ring of 65 entries until no frame on its way through the renderer uses them. While the renderer was held up by new shaders, the main loop filled the ring, and the game stopped itself by writing to address 0. This ended the opening films of two missions. The ring now gets twice the room before it is full.

### The game's own hang detector

A thread of the game raises a break point when the main loop has stood still for a few seconds, which would end the app during a long shader build. The break point now only leaves a line in the log. A test with the main loop held for 45 seconds went on playing.

### Waiting for the GPU

The Direct3D library asks whether the GPU has caught up in a loop without a pause (`sub_8309B788`). The check now yields for the first millisecond of a wait and then sleeps 0.1 ms at a time.

### Thread names

The game starts a thread and names it at once from outside. In the runtime the new thread stores its own first name at the same time, and when the two met, a string could be freed twice. The name is now dropped when the new thread has not started yet.

### Shader compilation

The app merges bundled recordings into its cache and displays **Preparing shaders** while Metal builds stored pipelines. A previously unseen shader can pause the game on first use. On macOS the store is under `~/Library/Caches/rexgpu-xenos-metal/shaders/shareable/`. Use [the merge tool](tools/merge_shader_store.py) with only this title's recordings. Keep the files private because they contain game code.

The renderer records a pipeline again for each combination of facts its draws had proven. [The reduction tool](tools/general_shader_store.py) keeps one general pipeline per group, which the renderer draws with while it builds the exact one behind the game: 13,220 recorded pipelines became 5,402.

### Leaving the app

iOS refuses GPU work from an app in the background. The app therefore finishes the submitted work and holds the renderer when it loses the foreground, and goes on when it returns. The pause was tested on a Mac for up to 45 seconds, after which the game went on at 30 FPS.

### Runtime patches

| Patch | Purpose |
| --- | --- |
| [0001](runtime-patches/0001-darwin-vm-region.patch) | Memory region queries on Darwin |
| [0002](runtime-patches/0002-ios-runtime-build.patch) | Build the runtime libraries for iPhoneOS |
| [0003](runtime-patches/0003-ios-metal-presentation.patch) | Present through the UIKit window's Metal layer |
| [0004](runtime-patches/0004-ios-guest-memory.patch) | Guest memory backing on iOS |
| [0005](runtime-patches/0005-stream-large-disc-images.patch) | Read large disc images in chunks when a whole-file mapping fails |
| [0006](runtime-patches/0006-ios-gpu-timing.patch) | GPU timing for the HUD |
| [0007](runtime-patches/0007-sdl-display-pixel-density.patch) | Selectable output pixel density |
| [0008](runtime-patches/0008-integer-resolve-destinations.patch) | Correct integer-format render-target copies |
| [0009](runtime-patches/0009-readback-size-limit.patch) | `gpu.xenos.readback_resolve_max_kb` |
| [0010](runtime-patches/0010-idle-yield-sleep.patch) | Idle workers sleep instead of spinning |
| [0011](runtime-patches/0011-guest-memory-uploads-at-submission-start.patch) | `gpu.vulkan.upload_guest_memory_at_submission_start` |
| [0012](runtime-patches/0012-pause-gpu-while-inactive.patch) | Stop GPU work while the app is not active |
| [0013](runtime-patches/0013-resolve-to-texture.patch) | `gpu.xenos.resolve_to_texture` |
| [0014](runtime-patches/0014-no-placeholder-pipelines.patch) | No render-thread stalls for shader compilation |
| [0015](runtime-patches/0015-reset-gpu-ring-on-initialization.patch) | Reset both GPU ring positions when a ring is initialized again |
| [0016](runtime-patches/0016-memexport-readback-changed-words.patch) | Copy back only the words a shader export changed |
| [0017](runtime-patches/0017-stream-large-packages.patch) | Read large STFS packages in chunks when a whole-file mapping fails |

Patches 0008, 0009 and 0011–0016 apply to the Vulkan fallback. On Metal, the app calls `RexMetalSetPaused` when it loses foreground access.

## Repository layout

| Path | Contents |
| --- | --- |
| `game_fixes.cpp`, `utility_drives.h`, `install_content.h` | Hooks into the game's code, the scratch drives and the second disc's packages, shared by both hosts |
| `ios-app/`, `ios-cpu/` | UIKit host, controls, audio and CPU build |
| `mac-app/` | Windowed test host, scripted SDL gamepad and test commands |
| `metal-driver/` | Renderer adapter, patches and build scripts |
| `tools/`, `templates/` | Disc verification, package extraction, shader merging and reduction, registration template |
| `local/` | Ignored private build files |

## License

The runtime patches and registration template retain the [ReXGlue license](third-party/ReXGlue-LICENSE). The driver headers mirror XeniOS and Xenia interfaces and retain their [license notice](third-party/XeniOS-LICENSE). The game and its assets belong to their respective owners.
