# DAVE THE DIVER

Native Linux ARM64 port of the official Android release, targeting PortMaster
handhelds. Under development; the packaged port is not playable yet.

The current code provides a file-backed AArch64 ELF loader, Android event loop,
synchronization and signal adapters, an AAudio callback bridge to the firmware's
SDL2 library, file-backed IL2CPP metadata pools, a Unity texture-upload buffer
cap, and streaming APK extraction and asset preparation. Setup supports Android
build 1.0.35, using Unity 6000.0.78f1 and IL2CPP. Game binaries and assets are
supplied by the user and are not included.

The JNI bootstrap handles native thread attachment, references, Java strings and
native method registration. String decoding preserves UTF-16 and JNI modified
UTF-8, with replacement of malformed ordinary UTF-8 input. Original `libmain.so`
registration and string handoff are verified on muOS and KNULLI. The guest-library
set loads explicitly registered images through their declared dependencies and
retains mappings until shutdown.
The Android dynamic-loader bridge supports handles for guest images and configured
resident firmware libraries, with thread-local errors; global/default/next scopes
remain unsupported. JNI method dispatch and Android services remain unfinished.
Thread adapters translate Android attributes to firmware pthreads and provide
stack queries, thread-local keys and one-time initialization. Raw Android TLS
accesses still need integration validation.
An explicit libc resolver provides compatible memory, string, numeric and formatting
functions through the firmware libraries, with Android errno and string adapters.
Filesystem imports use compile-time-checked Linux AArch64 metadata and directory
layouts. FILE adapters translate Android standard-stream identities and buffer
sizes to firmware stdio; ordinary streams stay opaque. Three variadic entry points
use C because Zig 0.14 disables AArch64 `va_start`. Locale handles, encoding
selection and monetary conventions follow Android's ABI without firmware locale
data. C-locale numeric/classification operations use firmware libc. Character and
bulk UTF-8 conversion own Android's byte-aligned state. Unicode-wide classification
still needs Android-compatible handling.
Clock and calendar imports use checked AArch64 layouts and the firmware's time
and timezone services.
Semaphores use Android's counter layout and Linux futexes, including process
sharing, absolute deadlines and signal interruption.
System queries use firmware values. `sysconf` translates the page-size aliases
and online-CPU query used by the original binaries; other IDs return `EINVAL`.
Raw syscalls and `prctl` use firmware libc's Linux AArch64 ABI. `ioctl` widens
Android's request value and retains the guest's kernel-layout argument buffer.
Socket operations use checked Linux AArch64 layouts, with Android's 32-bit
`poll` count and fortified descriptor-set bounds. Address resolution translates
Android flags, errors and result layouts through firmware libc. Numeric lookups
are tested; hostname DNS remains unverified and legacy host-database adapters
remain unfinished.
Android logging writes INFO and higher to stderr, preserves errno and bounds
formatted messages as liblog does. Assertions emit their details and abort.
`dladdr` identifies linked guest segments and their dynamic symbols, with
firmware lookup for native addresses. Paths remain valid until loader shutdown.
`dl_iterate_phdr` exposes guest and native program headers for range and unwind
lookups. Active iterations prevent guest mappings from being destroyed.
Owned AArch64 jump buffers preserve registers and signal masks within Android's
buffer size, with corruption and cross-thread checks.
Unity's inflate imports use the firmware's zlib with the Android AArch64 stream
layout, including guest allocation callbacks and zlib's version/size checks.
Compiled Android resource tables resolve package/type/name identifiers directly
from stored or deflated APK entries. Resource values and configuration selection
remain unfinished.

Build with Zig 0.14.1:

```sh
tools/zig.sh build -Doptimize=ReleaseSafe
tools/zig.sh build test
```

Set `ZIG` if the compiler is not on `PATH`. The default build targets Linux ARM64;
use `-Dtarget=native` for host-side asset preparation. `dave-setup` accepts a
directory of APKs or original extracted game files (`assets/` and
`lib/arm64-v8a/`), and a new output directory. The input files stay unchanged.
Setup verifies asset hashes before applying GLES3 and texture upload settings
and keeping common sound effects compressed in memory. It also removes unused
serialized type descriptions from verified bundles without changing object or
resource data. Encoded audio is unchanged.
For the A01 scene, setup removes an eager event-prefab reference and prunes its
bundle dependencies. The game retains its original loading path for that event.
Unknown versions fail without leaving a partial installation.
Run `python3 tests/setup_test.py <host-dave-setup>` for extraction regressions.
`tools/zig.sh build device-tests` builds the Linux ARM64 tests. Run
`loader-test /path/to/libfixture.so` for native loading, constructor lifecycle and
reverse-order finalization, and `looper-test` for event
dispatch, thread wakeups and cleanup.
`sync-test` checks mutex ownership, concurrent initialization, condition wakeups,
monotonic deadlines and read-write locks.
`signals-test` checks Android signal layouts, handlers, masks and thread wakeups.
`metadata-test` checks file-backed pool allocation, reclamation, resizing and fallback.
`audio-test` checks PCM callbacks, pause/resume and cleanup using SDL's dummy
driver; it produces no sound. Physical audio output is not yet validated.
Callback tests are skipped when the firmware's SDL omits the dummy driver.
Linux builds target kernel 4.9 or newer, including muOS H700 devices.
`jni-test` checks thread attachment, native registration, reference lifetime and
UTF-16/modified UTF-8 strings, including allocation failure cleanup.
`bundle-test` runs the asset bundle regressions on the device.
`libraries-test /path/to/libfixture.so /path/to/libdependent.so` checks guest
dependency loading, concurrent guest/firmware handles, constructor reentry and
shutdown cleanup.
`dlfcn-test /path/to/libfixture.so` checks the Android loader ABI, supported flags,
handle lookup, retained mappings and thread-local errors. Libraries use eager
relocation for both LAZY and NOW; NOLOAD checks resident images, and NODELETE
matches the set's existing lifetime policy. GLOBAL and special handles fail explicitly.
`threads-test` checks Android attribute layout, native stack bounds, default stack
size, thread-local destructors, concurrent initialization, thread exit and detach.
`libc-test` checks memory operations, numeric and variadic calling conventions,
error returns and shared-library destructor/fork-callback cleanup.
`filesystem-test` checks large sparse-file offsets, timestamps, metadata, links,
directory iteration, descriptor flags and private file mappings in temporary files.
`stdio-test` checks legacy and modern standard streams, bounded caller buffers,
formatted I/O, redirected stdout and stream error state.
`time-test` checks monotonic sleeps, clock errors, wall-clock consistency and
post-2038 calendar conversion without changing the system clock or timezone.
`semaphore-test` checks contention, count limits, timeout errors, signal handlers
and a shared-memory handoff between processes.
`system-test` checks configuration-ID translation, environment updates, kernel
structure bounds and thread identity.
It also checks raw syscall errors, pipe ioctls and thread-name restoration.
`socket-test` checks data transfer, readiness, EOF, errno and fatal descriptor-set
bounds checks using local sockets and child processes.
`netdb-test` checks numeric IPv4/IPv6 results, independent linked-list lifetimes,
hint validation and reverse-lookup buffer/error behavior without external DNS.
`log-test` checks formatted output, truncation, filtering, errno preservation
and assertion termination.
`jump-test` uses C callers and an assembly fixture to check return values,
callee-saved registers, signal masks, buffer bounds and invalid-jump termination.
`zlib-test` checks fragmented raw/zlib/gzip input, corrupt streams, ABI mismatch,
guest allocation callbacks and allocation failure against the firmware library.
`locale-test` checks locale aliases, thread/global selection, byte-width reporting,
base-handle lifetime, C-locale parsing, collation and Android monetary conventions.
`multibyte-test` checks split UTF-8 sequences, malformed input, state boundaries,
legacy conversion errors and Android's four-byte encoding limit.
It also checks bulk source-pointer updates, truncated input and output capacity.

Packaging uses `tools/package-portmaster.sh` and the official PortMaster-New
builder, selected with `PORTMASTER_NEW`. It requires a working game executable
and screenshots before it can produce an installable archive.

`tools/deploy.sh <ssh-host> <archive>` queues a built archive in PortMaster's
autoinstall directory on Spruce, muOS, KNULLI, ROCKNIX, dArkOS or AmberELEC.
Open PortMaster through the device frontend to install it.
