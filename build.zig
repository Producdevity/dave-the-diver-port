const std = @import("std");

pub fn build(b: *std.Build) void {
    const target = b.standardTargetOptions(.{ .default_target = .{
        .cpu_arch = .aarch64,
        .os_tag = .linux,
        .os_version_min = .{ .semver = .{ .major = 4, .minor = 9, .patch = 0 } },
        .abi = .gnu,
        .glibc_version = .{ .major = 2, .minor = 17, .patch = 0 },
    } });
    const optimize = b.standardOptimizeOption(.{});
    const codec_step = b.step("page-codecs", "Build the page compression library");
    const codecs = b.addStaticLibrary(.{ .name = "page-codecs", .target = target, .optimize = .ReleaseSafe });
    codecs.root_module.pic = true;
    addPageCodecSources(codecs, false);
    codecs.linkLibC();
    codec_step.dependOn(&b.addInstallArtifact(codecs, .{}).step);
    const codec_test_step = b.step("page-codec-tests", "Build page codec regression tests");
    const refault_tests = b.addExecutable(.{ .name = "refault-policy-test", .target = target, .optimize = .ReleaseSafe });
    refault_tests.addCSourceFile(.{ .file = b.path("tests/refault_policy_test.cpp"), .flags = &.{ "-std=c++17", "-O2", "-UNDEBUG" } });
    refault_tests.linkLibCpp();
    refault_tests.linkLibC();
    codec_test_step.dependOn(&b.addInstallArtifact(refault_tests, .{}).step);
    const residency_tests = b.addExecutable(.{ .name = "code-residency-test", .target = target, .optimize = .ReleaseSafe });
    residency_tests.addCSourceFile(.{ .file = b.path("tests/code_residency_test.cpp"), .flags = &.{ "-std=c++17", "-O2", "-UNDEBUG" } });
    residency_tests.linkLibCpp();
    residency_tests.linkLibC();
    codec_test_step.dependOn(&b.addInstallArtifact(residency_tests, .{}).step);
    const free_heap_tests = b.addExecutable(.{ .name = "free-heap-test", .target = target, .optimize = .ReleaseSafe });
    free_heap_tests.addCSourceFile(.{ .file = b.path("tests/free_heap_test.cpp"), .flags = &.{ "-std=c++17", "-O2", "-UNDEBUG" } });
    free_heap_tests.linkLibCpp();
    free_heap_tests.linkLibC();
    codec_test_step.dependOn(&b.addInstallArtifact(free_heap_tests, .{}).step);
    const codec_tests = b.addExecutable(.{ .name = "page-codec-test", .target = target, .optimize = .ReleaseSafe });
    codec_tests.addCSourceFile(.{ .file = b.path("tests/page_codec_test.cpp"), .flags = &.{ "-std=c++17", "-O2", "-UNDEBUG", "-fno-sanitize=undefined" } });
    addPageCodecSources(codec_tests, true);
    codec_tests.linkLibCpp();
    codec_tests.linkLibC();
    codec_tests.linkSystemLibrary("pthread");
    codec_test_step.dependOn(&b.addInstallArtifact(codec_tests, .{}).step);
    inline for (.{ "metadata-cache-test", "metadata-maintenance-test" }, .{ "tests/metadata_cache_test.cpp", "tests/metadata_maintenance_test.cpp" }) |name, source| {
        const metadata_cache_tests = b.addExecutable(.{ .name = name, .target = target, .optimize = .ReleaseSafe });
        metadata_cache_tests.addCSourceFile(.{ .file = b.path(source), .flags = &.{ "-std=c++17", "-O2", "-UNDEBUG", "-fno-sanitize=undefined" } });
        addPageCodecSources(metadata_cache_tests, true);
        metadata_cache_tests.linkLibCpp();
        metadata_cache_tests.linkLibC();
        metadata_cache_tests.linkSystemLibrary("pthread");
        codec_test_step.dependOn(&b.addInstallArtifact(metadata_cache_tests, .{}).step);
    }
    inline for (.{ "managed-cache-test", "metadata-loads-test", "type-queries-test", "collector-fast-test" }, .{ "tests/managed_cache_test.cpp", "tests/metadata_loads_test.cpp", "tests/type_queries_test.cpp", "tests/collector_fast_test.cpp" }) |name, file| {
        const executable = b.addExecutable(.{ .name = name, .target = target, .optimize = .ReleaseSafe });
        executable.addCSourceFile(.{ .file = b.path(file), .flags = &.{ "-std=c++17", "-O2", "-UNDEBUG", "-fno-sanitize=undefined" } });
        addPageCodecSources(executable, true);
        executable.linkLibCpp();
        executable.linkLibC();
        executable.linkSystemLibrary("pthread");
        codec_test_step.dependOn(&b.addInstallArtifact(executable, .{}).step);
    }
    const managed_test_step = b.step("managed-tests", "Build native managed adapter and ARM64 hook regression tests");
    const render_scale_tests = b.addExecutable(.{ .name = "render-scale-test", .target = target, .optimize = .ReleaseSafe });
    render_scale_tests.addCSourceFile(.{ .file = b.path("tests/render_scale_test.c"), .flags = &.{ "-std=c11", "-O2", "-UNDEBUG" } });
    const world_scale_policy = b.addStaticLibrary(.{ .name = "world-scale-policy", .root_source_file = b.path("src/runtime/graphics/world_scale_policy.zig"), .target = target, .optimize = .ReleaseSafe });
    render_scale_tests.linkLibrary(world_scale_policy);
    render_scale_tests.linkLibC();
    const render_scale_step = b.step("render-scale-tests", "Build render-scale regression tests");
    render_scale_step.dependOn(&b.addInstallArtifact(render_scale_tests, .{}).step);
    const overlay_tests = b.addExecutable(.{ .name = "overlay-activation-test", .target = target, .optimize = .ReleaseSafe });
    overlay_tests.addCSourceFile(.{ .file = b.path("tests/overlay_activation_test.c"), .flags = &.{ "-std=c11", "-O2", "-UNDEBUG" } });
    overlay_tests.linkLibC();
    render_scale_step.dependOn(&b.addInstallArtifact(overlay_tests, .{}).step);
    const overlay_references_tests = b.addExecutable(.{ .name = "overlay-references-test", .target = target, .optimize = .ReleaseSafe });
    overlay_references_tests.addCSourceFile(.{ .file = b.path("tests/overlay_references_test.c"), .flags = &.{ "-std=c11", "-O2", "-UNDEBUG" } });
    overlay_references_tests.linkLibC();
    render_scale_step.dependOn(&b.addInstallArtifact(overlay_references_tests, .{}).step);
    managed_test_step.dependOn(render_scale_step);
    const engine_tests = b.addExecutable(.{ .name = "engine-loop-test", .target = target, .optimize = .ReleaseSafe });
    engine_tests.addCSourceFile(.{ .file = b.path("tests/engine_loop_test.cpp"), .flags = &.{ "-std=c++17", "-O2", "-UNDEBUG", "-fno-sanitize=undefined" } });
    engine_tests.linkLibCpp();
    engine_tests.linkLibC();
    engine_tests.linkSystemLibrary("pthread");
    engine_tests.root_module.strip = true;
    managed_test_step.dependOn(&b.addInstallArtifact(engine_tests, .{}).step);
    const managed_tests = b.addExecutable(.{ .name = "managed-test", .target = target, .optimize = .ReleaseSafe });
    managed_tests.addCSourceFile(.{ .file = b.path("tests/managed_test.cpp"), .flags = &.{ "-std=c++17", "-O2", "-UNDEBUG", "-fno-sanitize=undefined" } });
    managed_tests.linkLibCpp();
    managed_tests.linkLibC();
    managed_test_step.dependOn(&b.addInstallArtifact(managed_tests, .{}).step);
    const unity_memory_tests = b.addExecutable(.{ .name = "unity-memory-test", .target = target, .optimize = .ReleaseSafe });
    unity_memory_tests.addCSourceFile(.{ .file = b.path("tests/unity_memory_test.cpp"), .flags = &.{ "-std=c++17", "-O2", "-UNDEBUG", "-fno-sanitize=undefined" } });
    unity_memory_tests.linkLibCpp();
    unity_memory_tests.linkLibC();
    unity_memory_tests.linkSystemLibrary("pthread");
    managed_test_step.dependOn(&b.addInstallArtifact(unity_memory_tests, .{}).step);
    const unity_log_tests = b.addExecutable(.{ .name = "unity-log-test", .target = target, .optimize = .ReleaseSafe });
    unity_log_tests.addCSourceFile(.{ .file = b.path("tests/unity_log_test.cpp"), .flags = &.{ "-std=c++17", "-O2", "-UNDEBUG", "-fno-sanitize=undefined" } });
    unity_log_tests.linkLibCpp();
    unity_log_tests.linkLibC();
    const unity_log_step = b.step("unity-log-tests", "Build native log binding tests");
    unity_log_step.dependOn(&b.addInstallArtifact(unity_log_tests, .{}).step);
    managed_test_step.dependOn(unity_log_step);
    const dependency_tests = b.addExecutable(.{ .name = "dependency-lifecycle-test", .target = target, .optimize = .ReleaseSafe });
    dependency_tests.addCSourceFile(.{ .file = b.path("tests/dependency_lifecycle_test.cpp"), .flags = &.{ "-std=c++17", "-O2", "-UNDEBUG", "-fno-sanitize=undefined" } });
    dependency_tests.linkLibCpp();
    dependency_tests.linkLibC();
    managed_test_step.dependOn(&b.addInstallArtifact(dependency_tests, .{}).step);
    const pause_tests = b.addExecutable(.{ .name = "pause-lifecycle-test", .target = target, .optimize = .ReleaseSafe });
    pause_tests.addCSourceFile(.{ .file = b.path("tests/pause_lifecycle_test.cpp"), .flags = &.{ "-std=c++17", "-O2", "-UNDEBUG", "-fno-sanitize=undefined" } });
    pause_tests.linkLibCpp();
    pause_tests.linkLibC();
    managed_test_step.dependOn(&b.addInstallArtifact(pause_tests, .{}).step);
    const managed_scene_tests = b.addExecutable(.{ .name = "scene-test", .target = target, .optimize = .ReleaseSafe });
    managed_scene_tests.addCSourceFiles(.{ .files = &.{ "tests/scene_test.cpp", "tests/scene_state_peer.cpp" }, .flags = &.{ "-std=c++17", "-O2", "-UNDEBUG", "-fno-sanitize=undefined" } });
    managed_scene_tests.linkLibCpp();
    managed_scene_tests.linkLibC();
    managed_test_step.dependOn(&b.addInstallArtifact(managed_scene_tests, .{}).step);
    const asset_lease_tests = b.addExecutable(.{ .name = "asset-lease-test", .target = target, .optimize = .ReleaseSafe });
    asset_lease_tests.addCSourceFile(.{ .file = b.path("tests/asset_lease_test.cpp"), .flags = &.{ "-std=c++17", "-O2", "-UNDEBUG", "-fno-sanitize=undefined" } });
    asset_lease_tests.linkLibCpp();
    asset_lease_tests.linkLibC();
    managed_test_step.dependOn(&b.addInstallArtifact(asset_lease_tests, .{}).step);
    const fish_asset_tests = b.addExecutable(.{ .name = "fish-spawn-assets-test", .target = target, .optimize = .ReleaseSafe });
    fish_asset_tests.addCSourceFile(.{ .file = b.path("tests/fish_spawn_assets_test.cpp"), .flags = &.{ "-std=c++17", "-O2", "-UNDEBUG", "-fno-sanitize=undefined" } });
    fish_asset_tests.linkLibCpp();
    fish_asset_tests.linkLibC();
    managed_test_step.dependOn(&b.addInstallArtifact(fish_asset_tests, .{}).step);
    const fish_binding_tests = b.addExecutable(.{ .name = "fish-bindings-test", .target = target, .optimize = .ReleaseSafe });
    fish_binding_tests.addCSourceFile(.{ .file = b.path("tests/fish_bindings_test.cpp"), .flags = &.{ "-std=c++17", "-O2", "-UNDEBUG", "-fno-sanitize=undefined" } });
    fish_binding_tests.linkLibCpp();
    fish_binding_tests.linkLibC();
    managed_test_step.dependOn(&b.addInstallArtifact(fish_binding_tests, .{}).step);
    const effect_binding_tests = b.addExecutable(.{ .name = "effect-bindings-test", .target = target, .optimize = .ReleaseSafe });
    effect_binding_tests.addCSourceFile(.{ .file = b.path("tests/effect_bindings_test.cpp"), .flags = &.{ "-std=c++17", "-O2", "-UNDEBUG", "-fno-sanitize=undefined" } });
    effect_binding_tests.linkLibCpp();
    effect_binding_tests.linkLibC();
    managed_test_step.dependOn(&b.addInstallArtifact(effect_binding_tests, .{}).step);
    const phone_node_tests = b.addExecutable(.{ .name = "phone-nodes-test", .target = target, .optimize = .ReleaseSafe });
    phone_node_tests.addCSourceFile(.{ .file = b.path("tests/phone_nodes_test.cpp"), .flags = &.{ "-std=c++17", "-O2", "-UNDEBUG", "-fno-sanitize=undefined" } });
    phone_node_tests.linkLibCpp();
    phone_node_tests.linkLibC();
    managed_test_step.dependOn(&b.addInstallArtifact(phone_node_tests, .{}).step);
    if (target.result.cpu.arch == .aarch64 and target.result.os.tag == .linux) {
        const host_heap_tests = b.addExecutable(.{ .name = "host-heap-test", .target = target, .optimize = .ReleaseSafe });
        host_heap_tests.addCSourceFile(.{ .file = b.path("tests/host_heap_test.cpp"), .flags = &.{ "-std=c++17", "-O2", "-UNDEBUG", "-fno-sanitize=undefined" } });
        host_heap_tests.linkLibCpp();
        host_heap_tests.linkLibC();
        host_heap_tests.linkSystemLibrary("pthread");
        managed_test_step.dependOn(&b.addInstallArtifact(host_heap_tests, .{}).step);
        const spawn_gate_tests = b.addExecutable(.{ .name = "fish-spawn-gate-test", .target = target, .optimize = .ReleaseSafe });
        spawn_gate_tests.addCSourceFiles(.{ .files = &.{ "tests/fish_spawn_gate_test.cpp", "src/runtime/managed/fish_spawn_gate.cpp" }, .flags = &.{ "-std=c++17", "-O2", "-UNDEBUG", "-fno-sanitize=undefined" } });
        spawn_gate_tests.linkLibCpp();
        spawn_gate_tests.linkLibC();
        managed_test_step.dependOn(&b.addInstallArtifact(spawn_gate_tests, .{}).step);
    }
    const typography_tests = b.addExecutable(.{ .name = "typography-test", .target = target, .optimize = .ReleaseSafe });
    typography_tests.addCSourceFile(.{ .file = b.path("tests/typography_test.cpp"), .flags = &.{ "-std=c++17", "-O2", "-UNDEBUG", "-fno-sanitize=undefined" } });
    typography_tests.linkLibCpp();
    typography_tests.linkLibC();
    managed_test_step.dependOn(&b.addInstallArtifact(typography_tests, .{}).step);
    const android_step = b.step("android-services", "Build the Android JNI service library (requires SDL2 headers)");
    const android_test_step = b.step("android-services-tests", "Build native Android service regression tests");
    const graphics_step = b.step("graphics", "Build the firmware SDL/EGL backend");
    const bridge_step = b.step("jni-library", "Build the Unity JNI bridge from maintained source");
    const graphics_test_step = b.step("graphics-tests", "Build native surface and controller regression tests");
    const texture_formats_tests = b.addExecutable(.{ .name = "texture-formats-test", .target = target, .optimize = .ReleaseSafe });
    texture_formats_tests.addCSourceFile(.{ .file = b.path("tests/texture_formats_test.cpp"), .flags = &.{ "-std=c++17", "-O2", "-UNDEBUG", "-fno-sanitize=undefined" } });
    texture_formats_tests.linkLibCpp();
    texture_formats_tests.linkLibC();
    graphics_test_step.dependOn(&b.addInstallArtifact(texture_formats_tests, .{}).step);
    if (headerPath(b, "sdl-include", "Directory containing firmware-compatible SDL2 headers", ".tools/deps/sdl2/include")) |sdl_include| {
        const graphics_tests = b.addExecutable(.{ .name = "graphics-test", .target = target, .optimize = .ReleaseSafe });
        graphics_tests.addIncludePath(.{ .cwd_relative = sdl_include });
        graphics_tests.addCSourceFile(.{ .file = b.path("tests/graphics_test.cpp"), .flags = &.{ "-std=c++17", "-O2", "-UNDEBUG", "-fno-sanitize=undefined" } });
        graphics_tests.linkLibCpp();
        graphics_tests.linkLibC();
        graphics_test_step.dependOn(&b.addInstallArtifact(graphics_tests, .{}).step);
        if (headerPath(b, "graphics-include", "Directory containing Khronos EGL and GLES3 headers", ".tools/deps/khronos")) |graphics_include| {
            const graphics = b.addStaticLibrary(.{ .name = "dave-graphics", .target = target, .optimize = optimize });
            graphics.root_module.pic = true;
            graphics.addIncludePath(.{ .cwd_relative = sdl_include });
            graphics.addIncludePath(.{ .cwd_relative = graphics_include });
            graphics.addCSourceFile(.{ .file = b.path("src/runtime/platform/sdl.cpp"), .flags = &.{ "-std=c++17", "-DEGL_NO_X11", "-O2", "-fno-sanitize=undefined" } });
            graphics.linkLibCpp();
            graphics.linkLibC();
            graphics.linkSystemLibrary("dl");
            graphics_step.dependOn(&b.addInstallArtifact(graphics, .{}).step);
            const bridge = b.addSharedLibrary(.{
                .name = "jni-library",
                .root_source_file = b.path("src/runtime/bridge.zig"),
                .target = target,
                .optimize = optimize,
            });
            bridge.root_module.addImport("resources", b.createModule(.{ .root_source_file = b.path("src/runtime/resources.zig") }));
            bridge.root_module.strip = true;
            bridge.root_module.addImport("jni_string", b.createModule(.{ .root_source_file = b.path("src/runtime/jni_string.zig") }));
            bridge.addIncludePath(.{ .cwd_relative = graphics_include });
            bridge.addCSourceFiles(.{ .files = &.{ "src/runtime/android/runtime.cpp", "src/runtime/platform/sdl.cpp", "src/runtime/engine.cpp", "src/runtime/memory/runtime.cpp", "src/runtime/memory/unity.cpp", "src/runtime/graphics/hooks.cpp", "src/runtime/catalogue/runtime.cpp", "src/runtime/catalogue/stream.cpp", "src/runtime/catalogue/index.cpp", "src/runtime/managed/fish_spawn_gate.cpp" }, .flags = &.{ "-std=c++17", "-DEnableJNIVMGC", "-DEGL_NO_X11", "-O2", "-fno-sanitize=undefined" } });
            bridge.addCSourceFile(.{ .file = b.path("src/runtime/graphics/compositor.c"), .flags = &.{ "-std=c11", "-O2", "-fno-sanitize=undefined" } });
            addPageCodecSources(bridge, false);
            addAndroidDependencies(b, bridge, sdl_include);
            bridge.linker_allow_shlib_undefined = false;
            bridge_step.dependOn(&b.addInstallArtifact(bridge, .{ .dest_dir = .{ .override = .bin }, .dest_sub_path = "jni-library.so" }).step);
        } else {
            graphics_step.dependOn(&b.addFail("Set -Dgraphics-include to Khronos EGL and GLES3 headers").step);
            bridge_step.dependOn(&b.addFail("Set -Dgraphics-include to Khronos EGL and GLES3 headers").step);
        }
        const android = b.addStaticLibrary(.{
            .name = "android-services",
            .root_source_file = b.path("src/runtime/android/resources_exports.zig"),
            .target = target,
            .optimize = optimize,
        });
        android.root_module.pic = true;
        android.root_module.addImport("resources", b.createModule(.{ .root_source_file = b.path("src/runtime/resources.zig") }));
        android.root_module.addImport("jni_string", b.createModule(.{ .root_source_file = b.path("src/runtime/jni_string.zig") }));
        android.addCSourceFile(.{ .file = b.path("src/runtime/android/runtime.cpp"), .flags = &.{ "-std=c++17", "-DEnableJNIVMGC", "-O2", "-fno-sanitize=undefined" } });
        addAndroidDependencies(b, android, sdl_include);
        android_step.dependOn(&b.addInstallArtifact(android, .{}).step);
        const string_abi = b.addStaticLibrary(.{
            .name = "android-string-test-abi",
            .root_source_file = b.path("src/runtime/jni_string.zig"),
            .target = target,
            .optimize = .ReleaseSafe,
        });
        string_abi.linkLibC();
        const android_tests = b.addExecutable(.{ .name = "android-services-test", .target = target, .optimize = .ReleaseSafe });
        android_tests.addCSourceFile(.{ .file = b.path("tests/android_services_test.cpp"), .flags = &.{ "-std=c++17", "-DEnableJNIVMGC", "-O2", "-UNDEBUG", "-fno-sanitize=undefined" } });
        android_tests.root_module.strip = true;
        android_tests.linkLibrary(string_abi);
        addAndroidDependencies(b, android_tests, sdl_include);
        android_test_step.dependOn(&b.addInstallArtifact(android_tests, .{}).step);
    } else {
        const missing = b.addFail("Set -Dsdl-include to SDL2 development headers");
        android_step.dependOn(&missing.step);
        android_test_step.dependOn(&missing.step);
        graphics_step.dependOn(&missing.step);
        graphics_test_step.dependOn(&missing.step);
        bridge_step.dependOn(&missing.step);
    }
    const diagnostic_module = b.createModule(.{ .root_source_file = b.path("src/runtime/diagnostics.zig") });
    const guest_pages_module = b.createModule(.{ .root_source_file = b.path("src/runtime/guest_pages.zig") });
    const setup = b.addExecutable(.{
        .name = "dave-setup",
        .root_source_file = b.path("src/setup.zig"),
        .target = target,
        .optimize = optimize,
    });
    addAstcSources(b, setup);
    const install_setup = b.addInstallArtifact(setup, .{});
    b.getInstallStep().dependOn(&install_setup.step);
    const setup_step = b.step("setup", "Build the APK and asset preparation tool");
    setup_step.dependOn(&install_setup.step);
    const runtime_step = b.step("runtime", "Build the Unity player (requires FFmpeg 4.4 headers)");
    if (headerPath(b, "ffmpeg-include", "Directory containing FFmpeg 4.4 development headers", ".tools/deps/ffmpeg")) |include| {
        const player = b.addExecutable(.{
            .name = "dave.aarch64",
            .root_source_file = b.path("src/main.zig"),
            .target = target,
            .optimize = optimize,
        });
        player.root_module.strip = true;
        player.addIncludePath(.{ .cwd_relative = include });
        player.addCSourceFiles(.{ .files = &.{ "src/runtime/stdio_variadic.c", "src/runtime/log_variadic.c", "src/runtime/diagnostics.c", "src/runtime/guest_memory.c", "src/runtime/guest_tls.c" }, .flags = &.{"-O2"} });
        player.addAssemblyFile(b.path("src/runtime/jump_aarch64.S"));
        player.linkLibC();
        player.linkSystemLibrary("m");
        player.linkSystemLibrary("dl");
        inline for (.{ "dlfcn", "threads", "sync", "signals", "looper", "libc", "filesystem", "stdio", "time", "semaphore", "system", "locale", "multibyte", "socket", "netdb", "log", "jump", "zlib" }) |name| {
            const module = b.createModule(.{ .root_source_file = b.path("src/runtime/" ++ name ++ ".zig") });
            if (comptime std.mem.eql(u8, name, "log") or std.mem.eql(u8, name, "stdio")) module.addImport("diagnostics", diagnostic_module);
            if (comptime std.mem.eql(u8, name, "filesystem") or std.mem.eql(u8, name, "stdio")) module.addImport("guest_pages", guest_pages_module);
            player.root_module.addImport(name, module);
        }
        player.root_module.addImport("guest_pages", guest_pages_module);
        const install_player = b.addInstallArtifact(player, .{});
        runtime_step.dependOn(&install_player.step);
        b.getInstallStep().dependOn(&install_player.step);
    } else {
        runtime_step.dependOn(&b.addFail("Set -Dffmpeg-include to FFmpeg 4.4 development headers").step);
    }
    const package_command = b.addSystemCommand(&.{ "sh", b.pathFromRoot("tools/package-portmaster.sh") });
    package_command.setCwd(b.path("."));
    package_command.step.dependOn(&install_setup.step);
    package_command.step.dependOn(runtime_step);
    package_command.step.dependOn(bridge_step);
    b.step("package", "Build the PortMaster archive").dependOn(&package_command.step);

    const tests = b.addTest(.{
        .root_source_file = b.path("src/setup.zig"),
        .target = b.graph.host,
    });
    addAstcSources(b, tests);
    const test_step = b.step("test", "Run setup, asset and loader tests");
    test_step.dependOn(&b.addRunArtifact(tests).step);
    const portrait_tests = b.addExecutable(.{ .name = "portrait-codec-test", .target = b.graph.host, .optimize = .ReleaseSafe });
    addAstcSources(b, portrait_tests);
    portrait_tests.addCSourceFile(.{ .file = b.path("tests/portrait_codec_test.cpp"), .flags = &.{"-std=c++14"} });
    test_step.dependOn(&b.addRunArtifact(portrait_tests).step);
    const native_asset_tests = b.addTest(.{ .root_source_file = b.path("src/assets/native.zig"), .target = b.graph.host });
    test_step.dependOn(&b.addRunArtifact(native_asset_tests).step);
    const resource_module = b.createModule(.{ .root_source_file = b.path("src/runtime/resources.zig") });
    const controller_ui_tests = b.addTest(.{ .root_source_file = b.path("src/assets/controller_ui.zig"), .target = b.graph.host });
    test_step.dependOn(&b.addRunArtifact(controller_ui_tests).step);
    const resource_tests = b.addTest(.{ .root_source_file = b.path("tests/resources_test.zig"), .target = b.graph.host });
    resource_tests.root_module.addImport("resources", resource_module);
    resource_tests.linkLibC();
    test_step.dependOn(&b.addRunArtifact(resource_tests).step);
    const bundle_tests = b.addTest(.{ .root_source_file = b.path("tests/bundle_test.zig"), .target = b.graph.host });
    bundle_tests.root_module.addImport("bundle", b.createModule(.{ .root_source_file = b.path("src/assets/bundle.zig") }));
    test_step.dependOn(&b.addRunArtifact(bundle_tests).step);
    const bundle_rebuild_tests = b.addTest(.{ .root_source_file = b.path("tests/bundle_rebuild_test.zig"), .target = b.graph.host });
    bundle_rebuild_tests.root_module.addImport("rebuild", b.createModule(.{ .root_source_file = b.path("src/assets/bundle_rebuild.zig") }));
    test_step.dependOn(&b.addRunArtifact(bundle_rebuild_tests).step);
    const hierarchy_tests = b.addTest(.{ .root_source_file = b.path("tests/hierarchy_test.zig"), .target = b.graph.host });
    hierarchy_tests.root_module.addImport("hierarchy", b.createModule(.{ .root_source_file = b.path("src/assets/hierarchy.zig") }));
    test_step.dependOn(&b.addRunArtifact(hierarchy_tests).step);
    const catalogue_tests = b.addTest(.{ .root_source_file = b.path("tests/catalogue_test.zig"), .target = b.graph.host });
    catalogue_tests.root_module.addImport("catalogue", b.createModule(.{ .root_source_file = b.path("src/assets/catalogue.zig") }));
    test_step.dependOn(&b.addRunArtifact(catalogue_tests).step);
    const catalogue_string_tests = b.addTest(.{ .root_source_file = b.path("tests/catalogue_strings_test.zig"), .target = b.graph.host });
    catalogue_string_tests.root_module.addImport("catalogue_strings", b.createModule(.{ .root_source_file = b.path("src/assets/catalogue_strings.zig") }));
    test_step.dependOn(&b.addRunArtifact(catalogue_string_tests).step);
    const type_tests = b.addTest(.{ .root_source_file = b.path("src/assets/type_trees.zig"), .target = b.graph.host });
    test_step.dependOn(&b.addRunArtifact(type_tests).step);
    const mesh_pose_tests = b.addTest(.{ .root_source_file = b.path("src/assets/mesh_pose.zig"), .target = b.graph.host });
    test_step.dependOn(&b.addRunArtifact(mesh_pose_tests).step);
    const catalogue_dependency_tests = b.addTest(.{ .root_source_file = b.path("src/assets/catalogue_dependencies.zig"), .target = b.graph.host });
    test_step.dependOn(&b.addRunArtifact(catalogue_dependency_tests).step);
    const lz4_tests = b.addTest(.{ .root_source_file = b.path("src/assets/lz4.zig"), .target = b.graph.host });
    test_step.dependOn(&b.addRunArtifact(lz4_tests).step);
    const shader_tests = b.addTest(.{ .root_source_file = b.path("src/assets/shader_blob.zig"), .target = b.graph.host });
    test_step.dependOn(&b.addRunArtifact(shader_tests).step);
    const asset_resource_tests = b.addTest(.{ .root_source_file = b.path("src/assets/resources.zig"), .target = b.graph.host });
    test_step.dependOn(&b.addRunArtifact(asset_resource_tests).step);
    const unity_tests = b.addTest(.{ .root_source_file = b.path("src/runtime/unity.zig"), .target = b.graph.host });
    test_step.dependOn(&b.addRunArtifact(unity_tests).step);
    const loading_tests = b.addTest(.{ .root_source_file = b.path("src/runtime/loading_window.zig"), .target = b.graph.host });
    test_step.dependOn(&b.addRunArtifact(loading_tests).step);
    const guest_pages_tests = b.addTest(.{ .root_source_file = b.path("src/runtime/guest_pages.zig"), .target = b.graph.host });
    test_step.dependOn(&b.addRunArtifact(guest_pages_tests).step);
    const texture_cache_tests = b.addTest(.{ .root_source_file = b.path("src/runtime/graphics/texture_cache_format.zig"), .target = b.graph.host });
    test_step.dependOn(&b.addRunArtifact(texture_cache_tests).step);
    const world_scale_tests = b.addTest(.{ .root_source_file = b.path("src/runtime/graphics/world_scale_policy.zig"), .target = b.graph.host });
    test_step.dependOn(&b.addRunArtifact(world_scale_tests).step);
    const camera_tests = b.addTest(.{ .root_source_file = b.path("src/runtime/camera_options.zig"), .target = b.graph.host });
    test_step.dependOn(&b.addRunArtifact(camera_tests).step);
    const metadata_tests = b.addTest(.{ .root_source_file = b.path("src/runtime/metadata.zig"), .target = b.graph.host });
    metadata_tests.linkLibC();
    test_step.dependOn(&b.addRunArtifact(metadata_tests).step);
    const navigation_tests = b.addTest(.{ .root_source_file = b.path("src/runtime/navigation/archive.zig"), .target = b.graph.host });
    test_step.dependOn(&b.addRunArtifact(navigation_tests).step);
    const navigation_buffer_tests = b.addTest(.{ .root_source_file = b.path("src/runtime/navigation/buffers.zig"), .target = b.graph.host });
    navigation_buffer_tests.linkLibC();
    addPageCodecSources(navigation_buffer_tests, false);
    test_step.dependOn(&b.addRunArtifact(navigation_buffer_tests).step);
    const jni_tests = b.addTest(.{ .root_source_file = b.path("tests/jni_test.zig"), .target = b.graph.host });
    jni_tests.root_module.addImport("jni", b.createModule(.{ .root_source_file = b.path("src/runtime/jni.zig") }));
    jni_tests.linkLibC();
    test_step.dependOn(&b.addRunArtifact(jni_tests).step);
    const string_module = b.createModule(.{ .root_source_file = b.path("src/runtime/jni_string.zig") });
    const string_tests = b.addTest(.{ .root_source_file = b.path("tests/jni_string_test.zig"), .target = b.graph.host });
    string_tests.root_module.addImport("jni_string", string_module);
    string_tests.linkLibC();
    test_step.dependOn(&b.addRunArtifact(string_tests).step);
    const fmt_step = b.step("fmt-check", "Check Zig formatting");
    fmt_step.dependOn(&b.addFmt(.{ .paths = &.{ "build.zig", "src", "tests" }, .check = true }).step);

    const device_tests = b.step("device-tests", "Build native ARM64 runtime tests");
    const native_navigation_tests = b.addTest(.{ .name = "navigation-archive-test", .root_source_file = b.path("src/runtime/navigation/archive.zig"), .target = target, .optimize = .ReleaseSafe });
    native_navigation_tests.linkLibC();
    device_tests.dependOn(&b.addInstallArtifact(native_navigation_tests, .{}).step);
    const depth_clear_tests = b.addTest(.{ .name = "depth-clear-test", .root_source_file = b.path("src/runtime/graphics/depth_clear.zig"), .target = target, .optimize = .ReleaseSafe });
    depth_clear_tests.linkLibC();
    device_tests.dependOn(&b.addInstallArtifact(depth_clear_tests, .{}).step);
    const native_navigation_buffer_tests = b.addTest(.{ .name = "navigation-buffers-test", .root_source_file = b.path("src/runtime/navigation/buffers.zig"), .target = target, .optimize = .ReleaseSafe });
    native_navigation_buffer_tests.linkLibC();
    addPageCodecSources(native_navigation_buffer_tests, false);
    device_tests.dependOn(&b.addInstallArtifact(native_navigation_buffer_tests, .{}).step);
    const navigation_lifecycle_tests = b.addExecutable(.{ .name = "navigation-lifecycle-test", .target = target, .optimize = .ReleaseSafe });
    navigation_lifecycle_tests.addCSourceFile(.{ .file = b.path("tests/navigation_lifecycle_test.cpp"), .flags = &.{ "-std=c++17", "-O2", "-UNDEBUG", "-fno-sanitize=undefined" } });
    navigation_lifecycle_tests.linkLibCpp();
    navigation_lifecycle_tests.linkLibC();
    device_tests.dependOn(&b.addInstallArtifact(navigation_lifecycle_tests, .{}).step);
    const catalogue_step = b.step("catalogue-tests", "Build native catalogue reader tests");
    const catalogue_reader_tests = b.addExecutable(.{ .name = "catalogue-reader-test", .target = target, .optimize = .ReleaseSafe });
    catalogue_reader_tests.addCSourceFile(.{ .file = b.path("tests/catalogue_reader_test.cpp"), .flags = &.{ "-std=c++17", "-O2", "-UNDEBUG", "-fno-sanitize=undefined" } });
    catalogue_reader_tests.addIncludePath(b.path("src/runtime"));
    catalogue_reader_tests.linkLibCpp();
    catalogue_reader_tests.linkLibC();
    const install_catalogue_tests = b.addInstallArtifact(catalogue_reader_tests, .{});
    catalogue_step.dependOn(&install_catalogue_tests.step);
    device_tests.dependOn(&install_catalogue_tests.step);
    const camera_step = b.step("camera-tests", "Build native camera option lifecycle tests");
    const native_camera_tests = b.addTest(.{ .name = "camera-options-test", .root_source_file = b.path("src/runtime/camera_options.zig"), .target = target, .optimize = .ReleaseSafe });
    const install_camera_tests = b.addInstallArtifact(native_camera_tests, .{});
    device_tests.dependOn(&install_camera_tests.step);
    camera_step.dependOn(&install_camera_tests.step);
    const camera_library = b.addStaticLibrary(.{ .name = "camera-options", .root_source_file = b.path("src/runtime/camera_options.zig"), .target = target, .optimize = .ReleaseSafe });
    const camera_abi_tests = b.addExecutable(.{ .name = "camera-options-abi-test", .target = target, .optimize = .ReleaseSafe });
    camera_abi_tests.addCSourceFile(.{ .file = b.path("tests/camera_options_abi_test.c"), .flags = &.{ "-O2", "-UNDEBUG" } });
    camera_abi_tests.linkLibrary(camera_library);
    camera_abi_tests.linkLibC();
    const install_camera_abi = b.addInstallArtifact(camera_abi_tests, .{});
    device_tests.dependOn(&install_camera_abi.step);
    camera_step.dependOn(&install_camera_abi.step);
    const diagnostic_tests = b.addExecutable(.{ .name = "diagnostics-test", .target = target, .optimize = .ReleaseSafe });
    diagnostic_tests.addCSourceFiles(.{ .files = &.{ "tests/diagnostics_test.c", "src/runtime/diagnostics.c" }, .flags = &.{ "-O2", "-UNDEBUG" } });
    diagnostic_tests.addIncludePath(b.path("src/runtime"));
    diagnostic_tests.linkLibC();
    device_tests.dependOn(&b.addInstallArtifact(diagnostic_tests, .{}).step);
    const audio_worker_tests = b.addExecutable(.{ .name = "audio-worker-test", .target = target, .optimize = .ReleaseSafe });
    audio_worker_tests.addCSourceFile(.{ .file = b.path("tests/audio_worker_test.cpp"), .flags = &.{ "-std=c++17", "-O2", "-fno-sanitize=undefined" } });
    audio_worker_tests.addIncludePath(b.path("src/runtime"));
    audio_worker_tests.linkLibCpp();
    audio_worker_tests.linkLibC();
    audio_worker_tests.linkSystemLibrary("pthread");
    const install_audio_worker = b.addInstallArtifact(audio_worker_tests, .{});
    device_tests.dependOn(&install_audio_worker.step);
    const player_tests = b.step("player-tests", "Build native player memory and sensor tests");
    const symbol_tests = b.addTest(.{ .name = "symbol-cache-test", .root_source_file = b.path("src/runtime/symbol_cache.zig"), .target = target, .optimize = .ReleaseSafe });
    const install_symbols = b.addInstallArtifact(symbol_tests, .{});
    player_tests.dependOn(&install_symbols.step);
    device_tests.dependOn(&install_symbols.step);
    const cache_step = b.step("memory-cache-tests", "Build native compressed-page tests");
    const restore_tests = b.addExecutable(.{ .name = "restore-pages-test", .target = target, .optimize = .ReleaseSafe });
    restore_tests.addCSourceFile(.{ .file = b.path("tests/restore_pages_test.cpp"), .flags = &.{ "-std=c++17", "-O2", "-UNDEBUG", "-fno-sanitize=undefined" } });
    restore_tests.addIncludePath(b.path("src/runtime"));
    restore_tests.linkLibCpp();
    restore_tests.linkLibC();
    restore_tests.linkSystemLibrary("pthread");
    const install_restore = b.addInstallArtifact(restore_tests, .{});
    cache_step.dependOn(&install_restore.step);
    device_tests.dependOn(&install_restore.step);
    const cache_tests = b.addExecutable(.{ .name = "compressed-pages-test", .target = target, .optimize = .ReleaseSafe });
    cache_tests.addCSourceFile(.{ .file = b.path("tests/compressed_pages_test.cpp"), .flags = &.{ "-std=c++17", "-O2", "-UNDEBUG", "-fno-sanitize=undefined" } });
    cache_tests.addIncludePath(b.path("src/runtime"));
    cache_tests.linkLibCpp();
    cache_tests.linkLibC();
    const install_cache = b.addInstallArtifact(cache_tests, .{});
    cache_step.dependOn(&install_cache.step);
    device_tests.dependOn(&install_cache.step);
    const collector_tests = b.addExecutable(.{ .name = "collector-cache-test", .target = target, .optimize = .ReleaseSafe });
    collector_tests.addCSourceFile(.{ .file = b.path("tests/collector_cache_test.cpp"), .flags = &.{ "-std=c++17", "-O2", "-UNDEBUG", "-fno-sanitize=undefined" } });
    collector_tests.addIncludePath(b.path("src/runtime"));
    collector_tests.linkLibCpp();
    collector_tests.linkLibC();
    const install_collector = b.addInstallArtifact(collector_tests, .{});
    cache_step.dependOn(&install_collector.step);
    device_tests.dependOn(&install_collector.step);
    const managed_heap_tests = b.addExecutable(.{ .name = "managed-heap-test", .target = target, .optimize = .ReleaseSafe });
    managed_heap_tests.addCSourceFile(.{ .file = b.path("tests/managed_heap_test.cpp"), .flags = &.{ "-std=c++17", "-O2", "-UNDEBUG", "-fno-sanitize=undefined" } });
    managed_heap_tests.linkLibCpp();
    managed_heap_tests.linkLibC();
    const install_managed_heap = b.addInstallArtifact(managed_heap_tests, .{});
    cache_step.dependOn(&install_managed_heap.step);
    device_tests.dependOn(&install_managed_heap.step);
    const pressure_tests = b.addExecutable(.{ .name = "memory-pressure-test", .target = target, .optimize = .ReleaseSafe });
    pressure_tests.addCSourceFile(.{ .file = b.path("tests/memory_pressure_test.cpp"), .flags = &.{ "-std=c++17", "-O2", "-UNDEBUG" } });
    pressure_tests.addIncludePath(b.path("src/runtime"));
    pressure_tests.linkLibCpp();
    pressure_tests.linkLibC();
    const install_pressure = b.addInstallArtifact(pressure_tests, .{});
    cache_step.dependOn(&install_pressure.step);
    device_tests.dependOn(&install_pressure.step);
    const cache_policy_tests = b.addExecutable(.{ .name = "cache-policy-test", .target = target, .optimize = .ReleaseSafe });
    cache_policy_tests.addCSourceFile(.{ .file = b.path("tests/cache_policy_test.cpp"), .flags = &.{ "-std=c++17", "-O2", "-UNDEBUG", "-fno-sanitize=undefined" } });
    cache_policy_tests.linkLibCpp();
    cache_policy_tests.linkLibC();
    cache_policy_tests.root_module.strip = true;
    const install_cache_policy = b.addInstallArtifact(cache_policy_tests, .{});
    cache_step.dependOn(&install_cache_policy.step);
    device_tests.dependOn(&install_cache_policy.step);
    const page_tests = b.addTest(.{ .name = "resident-pages-test", .root_source_file = b.path("src/runtime/resident_pages.zig"), .target = target, .optimize = .ReleaseSafe });
    const install_pages = b.addInstallArtifact(page_tests, .{});
    device_tests.dependOn(&install_pages.step);
    player_tests.dependOn(&install_pages.step);
    const sensor_looper = b.createModule(.{ .root_source_file = b.path("src/runtime/looper.zig") });
    const sensors_module = b.createModule(.{ .root_source_file = b.path("src/runtime/sensors.zig") });
    sensors_module.addImport("looper", sensor_looper);
    const sensor_tests = b.addTest(.{ .name = "sensors-test", .root_source_file = b.path("tests/sensors_test.zig"), .target = target, .optimize = .ReleaseSafe });
    sensor_tests.root_module.addImport("sensors", sensors_module);
    sensor_tests.root_module.addImport("looper", sensor_looper);
    sensor_tests.linkLibC();
    const install_sensors = b.addInstallArtifact(sensor_tests, .{});
    device_tests.dependOn(&install_sensors.step);
    player_tests.dependOn(&install_sensors.step);
    const memory_tests = b.addTest(.{ .name = "guest-memory-test", .root_source_file = b.path("tests/guest_memory_test.zig"), .target = target, .optimize = .ReleaseSafe });
    memory_tests.addCSourceFile(.{ .file = b.path("src/runtime/guest_memory.c"), .flags = &.{"-O2"} });
    memory_tests.linkLibC();
    const install_memory = b.addInstallArtifact(memory_tests, .{});
    device_tests.dependOn(&install_memory.step);
    player_tests.dependOn(&install_memory.step);
    const tls_tests = b.addTest(.{ .name = "guest-tls-test", .root_source_file = b.path("tests/guest_tls_test.zig"), .target = target, .optimize = .ReleaseSafe });
    tls_tests.root_module.addImport("dlfcn", b.createModule(.{ .root_source_file = b.path("src/runtime/dlfcn.zig") }));
    tls_tests.root_module.addImport("threads", b.createModule(.{ .root_source_file = b.path("src/runtime/threads.zig") }));
    tls_tests.addCSourceFile(.{ .file = b.path("src/runtime/guest_tls.c"), .flags = &.{"-O2"} });
    tls_tests.linkLibC();
    tls_tests.linkSystemLibrary("dl");
    const install_tls = b.addInstallArtifact(tls_tests, .{});
    device_tests.dependOn(&install_tls.step);
    player_tests.dependOn(&install_tls.step);
    const native_catalogue_dependency_tests = b.addTest(.{ .name = "catalogue-dependencies-test", .root_source_file = b.path("src/assets/catalogue_dependencies.zig"), .target = target, .optimize = .ReleaseSafe });
    device_tests.dependOn(&b.addInstallArtifact(native_catalogue_dependency_tests, .{}).step);
    const native_shader_tests = b.addTest(.{ .name = "shader-test", .root_source_file = b.path("src/assets/shader_blob.zig"), .target = target, .optimize = .ReleaseSafe });
    const native_mesh_pose_tests = b.addTest(.{ .name = "mesh-pose-test", .root_source_file = b.path("src/assets/mesh_pose.zig"), .target = target, .optimize = .ReleaseSafe });
    device_tests.dependOn(&b.addInstallArtifact(native_mesh_pose_tests, .{}).step);
    device_tests.dependOn(&b.addInstallArtifact(native_shader_tests, .{}).step);
    const native_string_tests = b.addTest(.{ .name = "jni-string-test", .root_source_file = b.path("tests/jni_string_test.zig"), .target = target, .optimize = .ReleaseSafe });
    native_string_tests.root_module.addImport("jni_string", string_module);
    native_string_tests.linkLibC();
    device_tests.dependOn(&b.addInstallArtifact(native_string_tests, .{}).step);
    const native_resource_tests = b.addTest(.{ .name = "resources-test", .root_source_file = b.path("tests/resources_test.zig"), .target = target, .optimize = .ReleaseSafe });
    native_resource_tests.root_module.addImport("resources", resource_module);
    native_resource_tests.linkLibC();
    device_tests.dependOn(&b.addInstallArtifact(native_resource_tests, .{}).step);
    const zlib_tests = b.addTest(.{
        .name = "zlib-test",
        .root_source_file = b.path("tests/zlib_test.zig"),
        .target = target,
        .optimize = .ReleaseSafe,
    });
    zlib_tests.root_module.addImport("zlib", b.createModule(.{ .root_source_file = b.path("src/runtime/zlib.zig") }));
    zlib_tests.linkLibC();
    zlib_tests.linkSystemLibrary("dl");
    device_tests.dependOn(&b.addInstallArtifact(zlib_tests, .{}).step);
    const native_jni_tests = b.addTest(.{
        .name = "jni-test",
        .root_source_file = b.path("tests/jni_test.zig"),
        .target = target,
        .optimize = .ReleaseSafe,
    });
    native_jni_tests.root_module.addImport("jni", b.createModule(.{ .root_source_file = b.path("src/runtime/jni.zig") }));
    native_jni_tests.linkLibC();
    device_tests.dependOn(&b.addInstallArtifact(native_jni_tests, .{}).step);
    const native_bundle_tests = b.addTest(.{
        .name = "bundle-test",
        .root_source_file = b.path("tests/bundle_test.zig"),
        .target = target,
        .optimize = .ReleaseSafe,
    });
    native_bundle_tests.root_module.addImport("bundle", b.createModule(.{ .root_source_file = b.path("src/assets/bundle.zig") }));
    device_tests.dependOn(&b.addInstallArtifact(native_bundle_tests, .{}).step);
    const native_rebuild_tests = b.addTest(.{
        .name = "bundle-rebuild-test",
        .root_source_file = b.path("tests/bundle_rebuild_test.zig"),
        .target = target,
        .optimize = .ReleaseSafe,
    });
    native_rebuild_tests.root_module.addImport("rebuild", b.createModule(.{ .root_source_file = b.path("src/assets/bundle_rebuild.zig") }));
    device_tests.dependOn(&b.addInstallArtifact(native_rebuild_tests, .{}).step);
    const native_hierarchy_tests = b.addTest(.{ .name = "hierarchy-test", .root_source_file = b.path("tests/hierarchy_test.zig"), .target = target, .optimize = .ReleaseSafe });
    native_hierarchy_tests.root_module.addImport("hierarchy", b.createModule(.{ .root_source_file = b.path("src/assets/hierarchy.zig") }));
    device_tests.dependOn(&b.addInstallArtifact(native_hierarchy_tests, .{}).step);
    const native_catalogue_tests = b.addTest(.{ .name = "catalogue-test", .root_source_file = b.path("tests/catalogue_test.zig"), .target = target, .optimize = .ReleaseSafe });
    native_catalogue_tests.root_module.addImport("catalogue", b.createModule(.{ .root_source_file = b.path("src/assets/catalogue.zig") }));
    device_tests.dependOn(&b.addInstallArtifact(native_catalogue_tests, .{}).step);
    const native_asset_resource_tests = b.addTest(.{ .name = "asset-resources-test", .root_source_file = b.path("src/assets/resources.zig"), .target = target, .optimize = .ReleaseSafe });
    device_tests.dependOn(&b.addInstallArtifact(native_asset_resource_tests, .{}).step);
    const native_catalogue_string_tests = b.addTest(.{ .name = "catalogue-strings-test", .root_source_file = b.path("tests/catalogue_strings_test.zig"), .target = target, .optimize = .ReleaseSafe });
    native_catalogue_string_tests.root_module.addImport("catalogue_strings", b.createModule(.{ .root_source_file = b.path("src/assets/catalogue_strings.zig") }));
    device_tests.dependOn(&b.addInstallArtifact(native_catalogue_string_tests, .{}).step);
    const native_metadata_tests = b.addTest(.{
        .name = "metadata-test",
        .root_source_file = b.path("src/runtime/metadata.zig"),
        .target = target,
        .optimize = .ReleaseSafe,
    });
    native_metadata_tests.linkLibC();
    device_tests.dependOn(&b.addInstallArtifact(native_metadata_tests, .{}).step);
    const fixture = b.addSharedLibrary(.{ .name = "fixture", .target = target, .optimize = .ReleaseFast });
    fixture.addCSourceFile(.{ .file = b.path("tests/fixtures/library.c"), .flags = &.{ "-fno-stack-protector", "-fno-sanitize=undefined" } });
    fixture.bundle_compiler_rt = false;
    const runner = b.addExecutable(.{
        .name = "loader-test",
        .root_source_file = b.path("tests/loader_test.zig"),
        .target = target,
        .optimize = .ReleaseSafe,
    });
    runner.root_module.addImport("loader", b.createModule(.{ .root_source_file = b.path("src/runtime/elf.zig") }));
    device_tests.dependOn(&b.addInstallArtifact(fixture, .{}).step);
    device_tests.dependOn(&b.addInstallArtifact(runner, .{}).step);
    const dependent = b.addSharedLibrary(.{ .name = "dependent", .target = target, .optimize = .ReleaseFast });
    dependent.addCSourceFile(.{ .file = b.path("tests/fixtures/dependent.c"), .flags = &.{ "-fno-stack-protector", "-fno-sanitize=undefined" } });
    dependent.linkLibrary(fixture);
    dependent.linker_allow_shlib_undefined = true;
    dependent.bundle_compiler_rt = false;
    device_tests.dependOn(&b.addInstallArtifact(dependent, .{}).step);
    const libraries_tests = b.addExecutable(.{
        .name = "libraries-test",
        .root_source_file = b.path("tests/libraries_test.zig"),
        .target = target,
        .optimize = .ReleaseSafe,
    });
    libraries_tests.root_module.addImport("libraries", b.createModule(.{ .root_source_file = b.path("src/runtime/libraries.zig") }));
    libraries_tests.linkLibC();
    device_tests.dependOn(&b.addInstallArtifact(libraries_tests, .{}).step);
    const dlfcn_tests = b.addExecutable(.{
        .name = "dlfcn-test",
        .root_source_file = b.path("tests/dlfcn_test.zig"),
        .target = target,
        .optimize = .ReleaseSafe,
    });
    dlfcn_tests.root_module.addImport("dlfcn", b.createModule(.{ .root_source_file = b.path("src/runtime/dlfcn.zig") }));
    dlfcn_tests.linkLibC();
    dlfcn_tests.linkSystemLibrary("dl");
    device_tests.dependOn(&b.addInstallArtifact(dlfcn_tests, .{}).step);
    const threads_tests = b.addTest(.{
        .name = "threads-test",
        .root_source_file = b.path("tests/threads_test.zig"),
        .target = target,
        .optimize = .ReleaseSafe,
    });
    threads_tests.root_module.addImport("threads", b.createModule(.{ .root_source_file = b.path("src/runtime/threads.zig") }));
    threads_tests.linkLibC();
    device_tests.dependOn(&b.addInstallArtifact(threads_tests, .{}).step);
    const libc_tests = b.addTest(.{
        .name = "libc-test",
        .root_source_file = b.path("tests/libc_test.zig"),
        .target = target,
        .optimize = .ReleaseSafe,
    });
    libc_tests.root_module.addImport("libc", b.createModule(.{ .root_source_file = b.path("src/runtime/libc.zig") }));
    libc_tests.linkLibC();
    libc_tests.linkSystemLibrary("m");
    device_tests.dependOn(&b.addInstallArtifact(libc_tests, .{}).step);
    const filesystem_tests = b.addTest(.{
        .name = "filesystem-test",
        .root_source_file = b.path("tests/filesystem_test.zig"),
        .target = target,
        .optimize = .ReleaseSafe,
    });
    const filesystem_module = b.createModule(.{ .root_source_file = b.path("src/runtime/filesystem.zig") });
    filesystem_module.addImport("guest_pages", guest_pages_module);
    filesystem_tests.root_module.addImport("filesystem", filesystem_module);
    filesystem_tests.linkLibC();
    device_tests.dependOn(&b.addInstallArtifact(filesystem_tests, .{}).step);
    const multibyte_tests = b.addTest(.{
        .name = "multibyte-test",
        .root_source_file = b.path("tests/multibyte_test.zig"),
        .target = target,
        .optimize = .ReleaseSafe,
    });
    multibyte_tests.root_module.addImport("multibyte", b.createModule(.{ .root_source_file = b.path("src/runtime/multibyte.zig") }));
    multibyte_tests.linkLibC();
    device_tests.dependOn(&b.addInstallArtifact(multibyte_tests, .{}).step);
    const locale_tests = b.addTest(.{
        .name = "locale-test",
        .root_source_file = b.path("tests/locale_test.zig"),
        .target = target,
        .optimize = .ReleaseSafe,
    });
    locale_tests.root_module.addImport("locale", b.createModule(.{ .root_source_file = b.path("src/runtime/locale.zig") }));
    locale_tests.linkLibC();
    device_tests.dependOn(&b.addInstallArtifact(locale_tests, .{}).step);
    const jump_tests = b.addExecutable(.{
        .name = "jump-test",
        .root_source_file = b.path("tests/jump_test.zig"),
        .target = target,
        .optimize = .ReleaseSafe,
    });
    jump_tests.root_module.addImport("jump", b.createModule(.{ .root_source_file = b.path("src/runtime/jump.zig") }));
    jump_tests.addCSourceFile(.{ .file = b.path("tests/fixtures/jump.c"), .flags = &.{"-O2"} });
    jump_tests.addAssemblyFile(b.path("src/runtime/jump_aarch64.S"));
    jump_tests.addAssemblyFile(b.path("tests/fixtures/jump_registers.S"));
    jump_tests.linkLibC();
    device_tests.dependOn(&b.addInstallArtifact(jump_tests, .{}).step);
    const log_tests = b.addTest(.{
        .name = "log-test",
        .root_source_file = b.path("tests/log_test.zig"),
        .target = target,
        .optimize = .ReleaseSafe,
    });
    const log_module = b.createModule(.{ .root_source_file = b.path("src/runtime/log.zig") });
    log_module.addImport("diagnostics", diagnostic_module);
    log_tests.root_module.addImport("log", log_module);
    log_tests.addCSourceFile(.{ .file = b.path("src/runtime/log_variadic.c") });
    log_tests.addCSourceFile(.{ .file = b.path("src/runtime/diagnostics.c"), .flags = &.{"-O2"} });
    log_tests.linkLibC();
    device_tests.dependOn(&b.addInstallArtifact(log_tests, .{}).step);
    const netdb_tests = b.addTest(.{
        .name = "netdb-test",
        .root_source_file = b.path("tests/netdb_test.zig"),
        .target = target,
        .optimize = .ReleaseSafe,
    });
    netdb_tests.root_module.addImport("netdb", b.createModule(.{ .root_source_file = b.path("src/runtime/netdb.zig") }));
    netdb_tests.linkLibC();
    device_tests.dependOn(&b.addInstallArtifact(netdb_tests, .{}).step);
    const socket_tests = b.addTest(.{
        .name = "socket-test",
        .root_source_file = b.path("tests/socket_test.zig"),
        .target = target,
        .optimize = .ReleaseSafe,
    });
    socket_tests.root_module.addImport("socket", b.createModule(.{ .root_source_file = b.path("src/runtime/socket.zig") }));
    socket_tests.linkLibC();
    device_tests.dependOn(&b.addInstallArtifact(socket_tests, .{}).step);
    const system_tests = b.addTest(.{
        .name = "system-test",
        .root_source_file = b.path("tests/system_test.zig"),
        .target = target,
        .optimize = .ReleaseSafe,
    });
    system_tests.root_module.addImport("system", b.createModule(.{ .root_source_file = b.path("src/runtime/system.zig") }));
    system_tests.linkLibC();
    device_tests.dependOn(&b.addInstallArtifact(system_tests, .{}).step);
    const semaphore_tests = b.addTest(.{
        .name = "semaphore-test",
        .root_source_file = b.path("tests/semaphore_test.zig"),
        .target = target,
        .optimize = .ReleaseSafe,
    });
    semaphore_tests.root_module.addImport("semaphore", b.createModule(.{ .root_source_file = b.path("src/runtime/semaphore.zig") }));
    semaphore_tests.linkLibC();
    device_tests.dependOn(&b.addInstallArtifact(semaphore_tests, .{}).step);
    const time_tests = b.addTest(.{
        .name = "time-test",
        .root_source_file = b.path("tests/time_test.zig"),
        .target = target,
        .optimize = .ReleaseSafe,
    });
    time_tests.root_module.addImport("time", b.createModule(.{ .root_source_file = b.path("src/runtime/time.zig") }));
    time_tests.linkLibC();
    device_tests.dependOn(&b.addInstallArtifact(time_tests, .{}).step);
    const stdio_tests = b.addTest(.{
        .name = "stdio-test",
        .root_source_file = b.path("tests/stdio_test.zig"),
        .target = target,
        .optimize = .ReleaseSafe,
    });
    const stdio_module = b.createModule(.{ .root_source_file = b.path("src/runtime/stdio.zig") });
    stdio_module.addImport("diagnostics", diagnostic_module);
    stdio_module.addImport("guest_pages", guest_pages_module);
    stdio_tests.root_module.addImport("stdio", stdio_module);
    stdio_tests.addCSourceFile(.{ .file = b.path("src/runtime/stdio_variadic.c"), .flags = &.{} });
    stdio_tests.addCSourceFile(.{ .file = b.path("src/runtime/diagnostics.c"), .flags = &.{"-O2"} });
    stdio_tests.linkLibC();
    device_tests.dependOn(&b.addInstallArtifact(stdio_tests, .{}).step);
    const looper_tests = b.addTest(.{
        .name = "looper-test",
        .root_source_file = b.path("tests/looper_test.zig"),
        .target = target,
        .optimize = .ReleaseSafe,
    });
    looper_tests.root_module.addImport("looper", b.createModule(.{ .root_source_file = b.path("src/runtime/looper.zig") }));
    looper_tests.linkLibC();
    device_tests.dependOn(&b.addInstallArtifact(looper_tests, .{}).step);
    const audio_tests = b.addTest(.{
        .name = "audio-test",
        .root_source_file = b.path("tests/audio_test.zig"),
        .target = target,
        .optimize = .ReleaseSafe,
    });
    audio_tests.root_module.addImport("aaudio", b.createModule(.{ .root_source_file = b.path("src/runtime/aaudio.zig") }));
    audio_tests.linkLibC();
    device_tests.dependOn(&b.addInstallArtifact(audio_tests, .{}).step);
    const sync_tests = b.addTest(.{
        .name = "sync-test",
        .root_source_file = b.path("tests/sync_test.zig"),
        .target = target,
        .optimize = .ReleaseSafe,
    });
    sync_tests.root_module.addImport("sync", b.createModule(.{ .root_source_file = b.path("src/runtime/sync.zig") }));
    sync_tests.linkLibC();
    device_tests.dependOn(&b.addInstallArtifact(sync_tests, .{}).step);
    const signals_tests = b.addTest(.{
        .name = "signals-test",
        .root_source_file = b.path("tests/signals_test.zig"),
        .target = target,
        .optimize = .ReleaseSafe,
    });
    signals_tests.root_module.addImport("signals", b.createModule(.{ .root_source_file = b.path("src/runtime/signals.zig") }));
    signals_tests.linkLibC();
    device_tests.dependOn(&b.addInstallArtifact(signals_tests, .{}).step);
}

fn headerPath(b: *std.Build, option: []const u8, description: []const u8, fallback: []const u8) ?[]const u8 {
    if (b.option([]const u8, option, description)) |path| return path;
    const path = b.pathFromRoot(fallback);
    std.fs.accessAbsolute(path, .{}) catch return null;
    return path;
}

fn addAndroidDependencies(b: *std.Build, artifact: *std.Build.Step.Compile, sdl_include: []const u8) void {
    artifact.addIncludePath(.{ .cwd_relative = sdl_include });
    artifact.addIncludePath(b.path("src/runtime"));
    artifact.addIncludePath(b.path("third_party/libjnivm/include"));
    artifact.addIncludePath(b.path("third_party/libjnivm/src/jnivm"));
    artifact.addIncludePath(b.path("third_party/libjnivm/src/jnivm/internal"));
    artifact.addIncludePath(b.path("third_party/tinyxml2"));
    artifact.addCSourceFile(.{ .file = b.path("third_party/tinyxml2/tinyxml2.cpp"), .flags = &.{ "-std=c++17", "-O2", "-fno-sanitize=undefined" } });
    inline for (.{ "internal/array", "internal/bytebuffer", "internal/field", "internal/method", "internal/string", "internal/stringUtil", "internal/findclass", "internal/jValuesfromValist", "internal/skipJNIType", "env", "method", "vm", "object" }) |name| {
        artifact.addCSourceFile(.{ .file = b.path("third_party/libjnivm/src/jnivm/" ++ name ++ ".cpp"), .flags = &.{ "-std=c++17", "-DEnableJNIVMGC", "-O2", "-fno-sanitize=undefined" } });
    }
    artifact.linkLibCpp();
    artifact.linkLibC();
    artifact.linkSystemLibrary("pthread");
    artifact.linkSystemLibrary("dl");
}

fn addPageCodecSources(artifact: *std.Build.Step.Compile, instrument: bool) void {
    const flags: []const []const u8 = if (instrument)
        &.{ "-O2", "-DZSTD_LEGACY_SUPPORT=0", "-DZSTD_DISABLE_ASM", "-fno-sanitize=undefined", "-Dmalloc=page_codec_test_malloc", "-Dcalloc=page_codec_test_calloc", "-Drealloc=page_codec_test_realloc" }
    else
        &.{ "-O2", "-DZSTD_LEGACY_SUPPORT=0", "-DZSTD_DISABLE_ASM", "-fno-sanitize=undefined" };
    artifact.addCSourceFiles(.{ .files = &.{
        "third_party/lz4/lz4.c",
        "third_party/zstd/lib/common/debug.c",
        "third_party/zstd/lib/common/entropy_common.c",
        "third_party/zstd/lib/common/error_private.c",
        "third_party/zstd/lib/common/fse_decompress.c",
        "third_party/zstd/lib/common/pool.c",
        "third_party/zstd/lib/common/threading.c",
        "third_party/zstd/lib/common/xxhash.c",
        "third_party/zstd/lib/common/zstd_common.c",
        "third_party/zstd/lib/compress/fse_compress.c",
        "third_party/zstd/lib/compress/hist.c",
        "third_party/zstd/lib/compress/huf_compress.c",
        "third_party/zstd/lib/compress/zstd_compress.c",
        "third_party/zstd/lib/compress/zstd_compress_literals.c",
        "third_party/zstd/lib/compress/zstd_compress_sequences.c",
        "third_party/zstd/lib/compress/zstd_compress_superblock.c",
        "third_party/zstd/lib/compress/zstd_double_fast.c",
        "third_party/zstd/lib/compress/zstd_fast.c",
        "third_party/zstd/lib/compress/zstd_lazy.c",
        "third_party/zstd/lib/compress/zstd_ldm.c",
        "third_party/zstd/lib/compress/zstd_opt.c",
        "third_party/zstd/lib/compress/zstd_preSplit.c",
        "third_party/zstd/lib/compress/zstdmt_compress.c",
        "third_party/zstd/lib/decompress/huf_decompress.c",
        "third_party/zstd/lib/decompress/zstd_ddict.c",
        "third_party/zstd/lib/decompress/zstd_decompress.c",
        "third_party/zstd/lib/decompress/zstd_decompress_block.c",
    }, .flags = flags });
}

fn addAstcSources(b: *std.Build, artifact: *std.Build.Step.Compile) void {
    artifact.addIncludePath(b.path("third_party/astcenc"));
    const sources = [_][]const u8{
        "src/assets/portrait_codec.cpp",
        "src/assets/texture_codec.cpp",
        "third_party/astcenc/astcenc_averages_and_directions.cpp",
        "third_party/astcenc/astcenc_block_sizes.cpp",
        "third_party/astcenc/astcenc_color_quantize.cpp",
        "third_party/astcenc/astcenc_color_unquantize.cpp",
        "third_party/astcenc/astcenc_compress_symbolic.cpp",
        "third_party/astcenc/astcenc_compute_variance.cpp",
        "third_party/astcenc/astcenc_decompress_symbolic.cpp",
        "third_party/astcenc/astcenc_diagnostic_trace.cpp",
        "third_party/astcenc/astcenc_entry.cpp",
        "third_party/astcenc/astcenc_find_best_partitioning.cpp",
        "third_party/astcenc/astcenc_ideal_endpoints_and_weights.cpp",
        "third_party/astcenc/astcenc_image.cpp",
        "third_party/astcenc/astcenc_integer_sequence.cpp",
        "third_party/astcenc/astcenc_mathlib.cpp",
        "third_party/astcenc/astcenc_mathlib_softfloat.cpp",
        "third_party/astcenc/astcenc_partition_tables.cpp",
        "third_party/astcenc/astcenc_percentile_tables.cpp",
        "third_party/astcenc/astcenc_pick_best_endpoint_format.cpp",
        "third_party/astcenc/astcenc_quantization.cpp",
        "third_party/astcenc/astcenc_symbolic_physical.cpp",
        "third_party/astcenc/astcenc_weight_align.cpp",
        "third_party/astcenc/astcenc_weight_quant_xfer_tables.cpp",
    };
    artifact.addCSourceFiles(.{ .files = &sources, .flags = &.{ "-std=c++14", "-O3", "-ffp-contract=off", "-fno-sanitize=undefined" } });
    artifact.root_module.addCMacro("ASTCENC_NEON", if (artifact.root_module.resolved_target.?.result.cpu.arch == .aarch64) "1" else "0");
    for ([_][]const u8{ "ASTCENC_SVE", "ASTCENC_SSE", "ASTCENC_AVX", "ASTCENC_F16C", "ASTCENC_POPCNT" }) |macro|
        artifact.root_module.addCMacro(macro, "0");
    artifact.linkLibCpp();
    artifact.linkLibC();
}
