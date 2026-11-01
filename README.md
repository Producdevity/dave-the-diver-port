# DAVE THE DIVER

Native Linux ARM64 port of the official Android release for PortMaster handhelds.
Under development; stable 30 FPS and full gameplay coverage remain unverified.
Users supply the game APKs or original extracted files. No game binaries or assets
are distributed.

The port targets Android build 1.0.41, Unity 6000.0.78f1 and IL2CPP. Setup verifies the
input before extracting and preparing graphics, audio and interface assets.
Unknown versions fail without leaving a partial installation. Input files and
existing installations remain unchanged.

Prepare the pinned Zig 0.14.1 toolchain and build headers once:

```sh
tools/bootstrap.sh
```

Build and package the current source, then queue it for PortMaster on a device:

```sh
PORTMASTER_NEW=/path/to/PortMaster-New tools/zig.sh build package -Doptimize=ReleaseSafe
tools/deploy.sh spruce-flip zig-out/davethediver.zip
```

Replace `spruce-flip` with another SSH host for Spruce, muOS, KNULLI, ROCKNIX,
dArkOS or AmberELEC. The package build
runs the official PortMaster checks and produces `zig-out/davethediver.zip`.
Open PortMaster from the device frontend to install it, then launch DAVE THE
DIVER from Ports. Place the complete supported APK set in `davethediver/apk`;
the first launch prepares the game through PortMaster's patcher.

To copy the installed game from an Android phone, enable USB debugging, connect
it by USB and accept the debugging prompt. With Android platform-tools and
Python 3.11 or newer installed, run:

```sh
adb devices -l
python3 tools/pull-apks.py PHONE_SERIAL dave-apk
```

Use the phone's serial from the device list. The script copies and verifies the
complete APK set from that phone into a new directory. Copy all resulting APKs
to `davethediver/apk` on the handheld; no phone save files are needed.

Build individual components and run checks with:

```sh
tools/zig.sh build -Doptimize=ReleaseSafe
tools/zig.sh build test fmt-check
tools/zig.sh build runtime jni-library -Doptimize=ReleaseSafe
```

Set `ZIG` to use another Zig 0.14.1 executable. Header paths can be overridden
with `-Dffmpeg-include`, `-Dsdl-include` and `-Dgraphics-include`.
The default target is Linux ARM64,
kernel 4.9 or newer. Use `-Dtarget=native` for host-side asset preparation.
`tools/zig.sh build setup -Dtarget=native` builds the setup tool for the host.
`dave-setup <input-directory> <new-output-directory>` accepts APKs or extracted
`assets/` and `lib/arm64-v8a/` directories. PortMaster uses `--install` for atomic
installation and recovery after interruption; `--check <directory>` rejects
incomplete preparation before launch. Setup also writes `texture-cache/`:
half-resolution copies of bilinear, non-mipmapped ASTC textures, which the
player uploads in place of the originals (about 2.5 minutes on an H700;
existing installations gain it on the next launch). The player accepts a prepared game-data
directory and loads `jni-library.so` beside the executable. Integration of the
remaining scene residency, memory and graphics adapters is still in progress.
Media extraction uses the firmware's FFmpeg 4.4 libraries; video decoding remains
unfinished.

`tools/zig.sh build android-services android-services-tests -Dsdl-include=/path/to/SDL2/include`
builds the Android service library and its native regression tests. The library
provides JNI services, local preferences, offline SDK callbacks and FMOD queued
audio; the graphics backend supplies the interface in `src/runtime/android/graphics.h`.

`tools/zig.sh build graphics graphics-tests -Dsdl-include=/path/to/SDL2/include -Dgraphics-include=/path/to/khronos`
builds the SDL/EGL backend and controller/surface tests. SDL2 and EGL are loaded
from the firmware and are not bundled.
The Khronos header directory must contain `EGL/`, `GLES3/` and `KHR/`.
`jni-library` builds the bridge, renderer loop and startup adapters from source.
On SDL's KMSDRM backend frames are presented from a separate thread so the render
thread does not wait for the previous page flip; `DAVE_PRESENT_THREAD=0` presents
directly and `DAVE_PRESENT_THREAD=1` uses the thread on other backends.
`DAVE_FRAME_STATS=1` logs frame-interval percentiles every 10 s and each frame
that takes 250 ms or longer.

`tools/zig.sh build managed-tests` builds native ARM64 tests for checked hooks
and managed API failure handling.

libjnivm, TinyXML-2 and the ASTC encoder sources and licenses are under `third_party/`.
The trust-store tests require OpenSSL.

`tools/zig.sh build device-tests` builds the native ARM64 adapter tests;
`player-tests` builds the sensor, memory-interception and resident-page tests.
`memory-cache-tests` builds `compressed-pages-test`, `collector-cache-test` and
`memory-pressure-test` for page restoration, storage accounting, collector
coordination and memory thresholds.
Run `python3 tests/setup_test.py <host-dave-setup>` for extraction regressions.
Tests do not establish complete gameplay or physical audio compatibility.
