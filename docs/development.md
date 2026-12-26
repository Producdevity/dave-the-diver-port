# Development

The target is Linux ARM64 with kernel 4.9 and glibc 2.17 or newer. `tools/bootstrap.sh` downloads Zig 0.14.1 and the SDL2, EGL, GLES and FFmpeg headers into `.tools/`. `tools/zig.sh` runs that Zig version. Set `ZIG` to use your own Zig 0.14.1.

## Build

```sh
tools/zig.sh build -Doptimize=ReleaseSafe
tools/zig.sh build package -Doptimize=ReleaseSafe
```

`package` needs `PORTMASTER_NEW` and runs the PortMaster checks. You can also build one part:

- `runtime` and `jni-library`: the player and the library with the Android services and game hooks
- `setup`: the asset converter. Add `-Dtarget=native` to run it on your computer
- `android-services` and `graphics`: the service library and the SDL/EGL backend on their own

Header paths can be changed with `-Dffmpeg-include`, `-Dsdl-include` and `-Dgraphics-include`.

## Deploy

```sh
tools/deploy.sh <ssh-host> zig-out/davethediver.zip
```

This copies the zip to PortMaster's `autoinstall` folder. Open PortMaster on the device to install it.

## Setup tool

```sh
dave-setup <apk-directory> <new-output-directory>
dave-setup --install apk gamedata
dave-setup --check gamedata
```

The first form also accepts an extracted `assets/` and `lib/arm64-v8a/`. The port uses `--install`. It replaces the old data only when the new data is complete, and can be run again after an interruption. `--check` fails if the data is incomplete.

Setup also writes `texture-cache/` with half-resolution copies of large textures and quarter-resolution controller glyphs, which the player uploads instead of the originals.

## Debug options

- `DAVE_FRAME_STATS=1` logs frame times every 10 seconds, and every frame of 250 ms or longer.
- `DAVE_PRESENT_THREAD=0` or `1` turns the presentation thread off or on. It's on by default with KMSDRM only.
- `DAVE_DEPTH_CLEAR_ELISION=0` turns off skipping repeated shadow map clears.

The port writes its log to `ports/davethediver/log.txt`.

## Tests

```sh
tools/zig.sh build test fmt-check
python3 tests/setup_test.py <host-dave-setup>
```

These run on your computer. Other suites, such as `device-tests`, `player-tests`, `managed-tests`, `memory-cache-tests`, `android-services-tests` and `graphics-tests`, are ARM64 programs that you copy to a device. `tools/zig.sh build --list-steps` lists all of them. The trust store tests need OpenSSL.

The tests cover the loader and runtime, not gameplay.
