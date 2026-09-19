# DAVE THE DIVER

Native Linux ARM64 port of the official Android release, targeting PortMaster
handhelds. Under development: game rendering, audio, controls and offline startup
are not implemented yet.

The current code provides a file-backed AArch64 ELF loader and a streaming APK
asset extractor. The inspected Android build is 1.0.35, using Unity 6000.0.78f1
and IL2CPP. Game binaries and assets are supplied by the user and are not included.

Build with Zig 0.14.1:

```sh
tools/zig.sh build -Doptimize=ReleaseSafe
tools/zig.sh build test
```

Set `ZIG` if the compiler is not on `PATH`. The default build targets Linux ARM64;
use `-Dtarget=native` for host-side asset preparation. `dave-setup` accepts a
directory of APKs and a new output directory, preserving the original archives.
Run `python3 tests/setup_test.py <host-dave-setup>` for extraction regressions.
`tools/zig.sh build device-tests` builds `loader-test` and `libfixture.so`; run
`loader-test /path/to/libfixture.so` on Linux ARM64 to test native execution.

Packaging uses `tools/package-portmaster.sh` and the official PortMaster-New
builder, selected with `PORTMASTER_NEW`. It requires a working game executable
and screenshots before it can produce an installable archive.

`tools/deploy.sh <ssh-host> <archive>` queues a built archive in PortMaster's
autoinstall directory on Spruce, muOS, KNULLI, ROCKNIX, dArkOS or AmberELEC.
Open PortMaster through the device frontend to install it.
