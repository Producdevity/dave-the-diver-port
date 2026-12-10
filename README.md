# DAVE THE DIVER - Linux ARM port

Runs the Android version of DAVE THE DIVER natively on Linux ARM64 handhelds through PortMaster, without Android and without emulation.

**This is not finished.** You can dive, catch fish and run the restaurant, but it's slow in places and it only works with one version of the game. I don't have the time to continue working on it right now, so the source is here for anyone who wants to pick it up.

No game files are included. You need your own copy of the Android game.

<p align="center">
<img src="docs/images/boat.png" alt="The boat on a Miyoo Flip" width="270">
<img src="docs/images/reef.png" alt="Start of a dive on an RG40XX-H" width="270">
<img src="docs/images/deeper.png" alt="Deeper in the Blue Hole on an RG40XX-H" width="270">
</p>

## Read this first

- **Only Android version 1.0.41 (version code 171) works.** Setup refuses every other version. Google Play was already on 1.0.49 when I wrote this (December 2026), so a fresh install from the Play Store will not work. You need a phone that still has 1.0.41 on it.
- **The Android game is a free trial with a one-time purchase.** The port has no Google Play billing and doesn't touch the game's ownership check, so expect it to behave like the trial, even if you bought the game. I haven't played past the early game.
- Cloud saves, achievements and the store don't work. Video playback isn't finished.

## How it runs

| Device | Firmware | Boat | Diving |
| --- | --- | --- | --- |
| Miyoo Flip | Spruce | 30 FPS | 18 to 29 FPS |
| Anbernic RG40XX-H | KNULLI | 20 FPS | 18 to 27 FPS |
| R36S | AmberELEC | not measured | not measured |

The R36S gets to the title screen. I haven't tested muOS, ROCKNIX or dArkOS.

Getting to the title screen takes about 100 seconds on the RG40XX-H and starting a dive takes about another minute. The screen looks frozen while it loads. There are also short freezes when you swim into a new area. All of these devices have 1 GB of RAM, and most of the work went into making the game fit in that.

## Install

You need:

- A handheld with PortMaster, 1 GB of RAM and about 8 GB of free space
- An Android phone with DAVE THE DIVER 1.0.41 installed
- A computer with [adb](https://developer.android.com/tools/releases/platform-tools) (Android platform-tools)

### 1. Copy the APKs from your phone

The game is split into several APKs and you need all of them.

1. On the phone, open **Settings > About phone** and tap **Build number** seven times. Then turn on **USB debugging** in **Developer options**.
2. Connect the phone with USB and accept the debugging prompt. This should show your phone as `device`:

   ```sh
   adb devices
   ```

3. Check the version. It has to say `versionName=1.0.41`:

   ```sh
   adb shell "dumpsys package com.mintrocket.drmobile | grep versionName"
   ```

   If it does, turn off auto-update for the game in the Play Store, or you'll lose it.

4. List the APKs:

   ```sh
   adb shell pm path com.mintrocket.drmobile
   ```

   You should get nine lines that start with `package:`. One is `base.apk`, the others start with `split_`.

5. Pull every file from that list into one folder. You can run `adb pull <path>` for each line, without the `package:` part, or do them all at once.

   macOS and Linux:

   ```sh
   mkdir dave-apk
   adb shell pm path com.mintrocket.drmobile | tr -d '\r' | sed 's/^package://' | while read -r apk; do adb pull "$apk" dave-apk/ </dev/null; done
   ```

   Windows (PowerShell):

   ```powershell
   mkdir dave-apk
   adb shell pm path com.mintrocket.drmobile | ForEach-Object { adb pull $_.Trim().Replace("package:", "") dave-apk/ }
   ```

You should end up with nine APKs, about 3.5 GB in total. Don't rename them.

If you have Python 3.11 or newer, `python3 tools/pull-apks.py PHONE_SERIAL dave-apk` does steps 4 and 5 and checks the checksums too. `adb devices` shows the serial.

### 2. Install the port

1. Download `davethediver.zip` from the [releases page](https://github.com/Producdevity/dave-the-diver-port/releases).
2. Put it in PortMaster's `autoinstall` folder on the handheld and open PortMaster. You can also extract the zip into your ports folder yourself.
3. Copy all nine APKs to `ports/davethediver/apk/`. Create the `apk` folder if it isn't there.
4. Start DAVE THE DIVER from Ports. The first launch unpacks and converts the game, which takes a while. Keep the device charged and let it finish.

Leave the APKs where they are after setup, the game still reads from them. If setup fails, the reason is in `ports/davethediver/setup.log`. `UnsupportedGameVersion` means the APKs are not 1.0.41.

Saves are in `ports/davethediver/savedata`.

## How it works

The game is built with Unity 6 and IL2CPP, and the Android version already ships ARM64 code. The port loads those libraries on Linux and provides what they expect from Android:

- `src/main.zig` and `src/runtime/` load the Android libraries and implement bionic, JNI, the Android services, graphics, audio and input on top of SDL2 and EGL.
- `src/runtime/memory/` compresses and restores memory that Unity and IL2CPP aren't using. Without this the game doesn't fit.
- `src/runtime/managed/`, `navigation/`, `catalogue/` and `ui/` hook the game itself, to load less of the world at once and make the UI readable on a small screen.
- `src/assets/` and `src/setup.zig` convert the game files during setup.

The last two groups are made for 1.0.41. The asset edits check hashes and object IDs of that exact build, so supporting a newer version means redoing those. That would be the first thing to work on.

## Build

```sh
tools/bootstrap.sh
PORTMASTER_NEW=/path/to/PortMaster-New tools/zig.sh build package -Doptimize=ReleaseSafe
```

This creates `zig-out/davethediver.zip`. You need Python 3 and a checkout of [PortMaster-New](https://github.com/PortsMaster/PortMaster-New). See [docs/development.md](docs/development.md) for tests, deploying over SSH and debug options.

## Contributing

Pull requests and forks are welcome. If you get it running on a device that isn't in the table, open an issue and let me know how it went.

If you use coding agents, my [handheld development skill](https://github.com/Producdevity/sbc-handheld-development-skill) might help. I used it on this port for deploying, input, screenshots and profiling on the devices.

## License

The source is [MIT](LICENSE), with some parts adapted from AOSP under their own license. The libraries in `third_party/` keep their own licenses.

DAVE THE DIVER belongs to MINTROCKET. This is an unofficial fan project and isn't affiliated with them.
