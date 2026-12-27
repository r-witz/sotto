const std = @import("std");

const files = [_][]const u8{
    "base.c",           "text.c",         "search.c",          "library_search.c", "library_lists.c", "library_albums.c", "library_memory.c",
    "library_import.c", "library_save.c", "library_records.c", "library_open.c",   "lists.c",         "home.c",           "queue.c",
    "store.c",          "tags.c",         "tags_text.c",       "scan.c",           "json.c",          "image_jpeg.c",     "image_png.c",
    "image_scale.c",    "image_write.c",
};
// What waits for a disk or a server anyway, and Wuffs (33 KB less, only lossy WebP is slower): built for size.
const small_files = [_][]const u8{
    "store_disk.c", "files.c",        "pictures.c",     "lyrics.c",        "genres.c",         "md5.c",         "tags_asf.c",
    "tags_id3.c",   "tags_mkv.c",     "tags_mp4.c",     "tags_mpeg.c",     "tags_ogg.c",       "tags_other.c",  "tags_riff.c",
    "tags_cjk.c",   "cache.c",        "image.c",        "net.c",           "server.c",         "server_send.c", "server_sign_in.c",
    "subsonic.c",   "jellyfin.c",     "plex.c",         "hifi.c",          "pieces.c",         "stream.c",      "stream_disk.c",
    "player.c",     "sotto.c",
    "sotto_scan.c", "sotto_places.c", "sotto_server.c", "sotto_measure.c", "sotto_accounts.c", "sotto_calls.c", "image_wuffs.c",
};
// What decodes, joins, changes and hands out the sound (audio.h).
const audio_files = [_][]const u8{
    "audio_reader.c",   "audio_source.c", "audio_conceal.c",  "audio_convert.c", "audio_ffmpeg.c", "audio_dsd.c",    "audio_dop.c",
    "audio_loudness.c", "audio_eq.c",     "audio_resample.c", "audio_fft.c",     "audio_player.c", "audio_device.c",
};

// Our own code stops at once on an overflow or an access out of bounds, in released builds too.
const traps = [_][]const u8{
    "-fno-sanitize=all",   "-fsanitize=bounds,signed-integer-overflow,shift", "-fsanitize-trap=all",
    "-fvisibility=hidden", "-ffunction-sections",                             "-fdata-sections",
};
const flags = traps ++ [_][]const u8{ "-std=gnu11", "-Wall", "-Wextra", "-Wshadow", "-Werror" };
const small_flags = flags ++ [_][]const u8{"-Os"};
// Sound and colours: exact arithmetic, the same result everywhere.
const audio_flags = flags ++ [_][]const u8{ "-Wno-unused-parameter", "-ffp-contract=off", "-fno-math-errno" };
const color_flags = [_][]const u8{
    "-std=c11", "-Wall", "-Wextra", "-Werror", "-ffp-contract=off", "-fno-math-errno", "-fvisibility=hidden", "-fno-sanitize=all",
};
const miniaudio_flags = [_][]const u8{
    "-std=gnu11", "-w", "-Os", "-ffunction-sections", "-fdata-sections", "-fvisibility=hidden", "-fno-sanitize=all", "-fno-strict-aliasing",
};

// Nothing that is built may say where: in debug information, and wherever a compiler writes the name of a file.
fn placeless(b: *std.Build, given: []const []const u8) []const []const u8 {
    const root = b.fmt("{f}", .{b.root});
    var out: std.ArrayList([]const u8) = .empty;
    out.appendSlice(b.allocator, given) catch @panic("OOM");
    out.appendSlice(b.allocator, &.{ b.fmt("-ffile-prefix-map={s}/=", .{root}), "-fdebug-compilation-dir=." }) catch @panic("OOM");
    return out.items;
}

const Options = struct { optimize: std.builtin.OptimizeMode, http: bool, ffmpeg: std.Build.LazyPath, ndk: ?[]const u8 };

// zig brings the C library of every system but Android: that one comes with the NDK of Google.
fn useNdk(b: *std.Build, lib: *std.Build.Step.Compile, o: Options) void {
    const t = lib.rootModuleTarget();
    if (!t.abi.isAndroid()) return;
    const ndk = o.ndk orelse @panic("Android: -Dndk=the folder of the NDK, or ANDROID_NDK_HOME");
    const triple = switch (t.cpu.arch) {
        .aarch64 => "aarch64-linux-android",
        .x86_64 => "x86_64-linux-android",
        .arm => "arm-linux-androideabi",
        else => @panic("no Android for this processor"),
    };
    const usr = b.fmt("{s}/toolchains/llvm/prebuilt/linux-x86_64/sysroot/usr", .{ndk});
    const headers = b.fmt("{s}/include", .{usr});
    const libraries = b.fmt("{s}/lib/{s}/{d}", .{ usr, triple, t.os.version_range.linux.android });
    const text = b.fmt(
        \\include_dir={s}
        \\sys_include_dir={s}/{s}
        \\crt_dir={s}
        \\msvc_lib_dir=
        \\kernel32_lib_dir=
        \\cc_dir={s}
        \\darwin_sdk_dir=
        \\
    , .{ headers, headers, triple, libraries, libraries });
    lib.setLibCFile(b.addWriteFiles().add("libc.txt", text));
    lib.root_module.addSystemIncludePath(.{ .cwd_relative = b.fmt("{s}/include/{s}", .{ usr, triple }) });
}

const Unit = struct { file: []const u8, flags: []const []const u8 };
// All that is compiled, from src.
fn units(b: *std.Build, t: std.Target, o: Options) []const Unit {
    var out: std.ArrayList(Unit) = .empty;
    const Group = struct { files: []const []const u8, flags: []const []const u8, wanted: bool = true };
    for ([_]Group{
        .{ .files = &files, .flags = &flags },
        .{ .files = &small_files, .flags = &small_flags },
        .{ .files = &.{if (t.os.tag == .windows) "host_windows.c" else "host_curl.c"}, .flags = &flags, .wanted = o.http },
        .{ .files = &.{"sotto_web.c"}, .flags = &flags, .wanted = t.cpu.arch.isWasm() },
        .{ .files = &audio_files, .flags = &audio_flags },
        .{ .files = &.{"audio_miniaudio.c"}, .flags = &miniaudio_flags, .wanted = !t.cpu.arch.isWasm() },
        .{ .files = &.{"color.c"}, .flags = &color_flags },
    }) |group| {
        if (!group.wanted) continue;
        for (group.files) |file| {
            out.append(b.allocator, .{ .file = b.fmt("src/{s}", .{file}), .flags = placeless(b, group.flags) }) catch @panic("OOM");
        }
    }
    return out.items;
}

// symbols: with debug information.
fn module(b: *std.Build, target: std.Build.ResolvedTarget, o: Options, symbols: bool, what: []const Unit) *std.Build.Module {
    const m = b.createModule(.{ .target = target, .optimize = o.optimize, .pic = true, .strip = !symbols and o.optimize != .debug, .link_libc = true });
    m.addSystemIncludePath(b.path("vendor"));
    m.addSystemIncludePath(o.ffmpeg.path(b, "include"));
    if (o.http) m.addCMacro("SO_CURL", "1");
    // Zig has no headers of Apple's frameworks: without sound, unless built on a Mac.
    if (target.result.os.tag == .macos) m.addCMacro("MA_NO_COREAUDIO", "1");
    for (what) |unit| m.addCSourceFile(.{ .file = b.path(unit.file), .flags = unit.flags });
    return m;
}

// Android on 32-bit ARM: zig 0.17 compiles it without the floating point unit, so the compiler of the NDK does it. Only the shared library.
fn withNdk(b: *std.Build, target: std.Target, o: Options) void {
    const ndk = o.ndk orelse @panic("Android: -Dndk=the folder of the NDK, or ANDROID_NDK_HOME");
    const clang = b.fmt("{s}/toolchains/llvm/prebuilt/linux-x86_64/bin/armv7a-linux-androideabi29-clang", .{ndk});
    const link = b.addSystemCommand(&.{ clang, "-shared", "-s", "-lm", "-llog", "-ldl" });
    link.addArgs(&.{ "-Wl,--gc-sections", "-Wl,-z,defs", "-Wl,-soname,libsotto.so", "-Wl,-rpath,$ORIGIN", "-o" });
    const library = link.addOutputFileArg("libsotto.so");
    for (units(b, target, o)) |unit| {
        const one = b.addSystemCommand(&.{ clang, "-c", "-fPIC", "-DSOTTO_SHARED=1", if (o.optimize == .small) "-Os" else "-O2" });
        one.addArgs(unit.flags); // miniaudio's own -Os comes after and counts
        one.addPrefixedDirectoryArg("-isystem", b.path("vendor"));
        one.addPrefixedDirectoryArg("-isystem", o.ffmpeg.path(b, "include"));
        one.addArgs(&.{ "-MD", "-MF" });
        _ = one.addDepFileOutputArg("deps.d");
        one.addFileArg(b.path(unit.file));
        one.addArg("-o");
        link.addFileArg(one.addOutputFileArg("one.o"));
    }
    link.addFileArg(o.ffmpeg.path(b, "lib/libaeffmpeg.so"));
    b.getInstallStep().dependOn(&b.addInstallFile(library, "lib/libsotto.so").step);
    b.getInstallStep().dependOn(&b.addInstallFile(o.ffmpeg.path(b, "lib/libaeffmpeg.so"), "lib/libaeffmpeg.so").step);
    b.getInstallStep().dependOn(&b.addInstallFile(b.path("include/sotto.h"), "include/sotto.h").step);
}

fn sharedLibrary(b: *std.Build, m: *std.Build.Module, o: Options) *std.Build.Step.Compile {
    const t = m.resolved_target.?.result;
    m.addCMacro("SOTTO_SHARED", "1");
    m.addLibraryPath(o.ffmpeg.path(b, "lib"));
    m.linkSystemLibrary("aeffmpeg", .{ .use_pkg_config = .no });
    if (t.os.tag == .windows) for ([_][]const u8{ "bcrypt", "ole32", "winhttp" }) |system| m.linkSystemLibrary(system, .{});
    m.addRPathSpecial(if (t.os.tag == .macos) "@loader_path" else "$ORIGIN"); // the two libraries lie side by side
    const shared = b.addLibrary(.{ .name = "sotto", .linkage = .dynamic, .root_module = m });
    shared.link_gc_sections = true;
    if (t.ofmt == .elf) shared.linker_allow_shlib_undefined = false;
    if (t.abi.isAndroid()) shared.link_z_max_page_size = 16384; // Android 15 devices with 16 KB pages
    shared.each_lib_rpath = false;
    useNdk(b, shared, o);
    return shared;
}

// The names of the functions of sotto.h, so that the list of what the wasm file exports is written once.
fn exported(b: *std.Build) []const []const u8 {
    var names: std.ArrayList([]const u8) = .empty;
    var lines = std.mem.splitScalar(u8, @embedFile("include/sotto.h"), '\n');
    while (lines.next()) |line| if (std.mem.startsWith(u8, line, "SOTTO_API ")) {
        const end = std.mem.indexOfScalar(u8, line, '(') orelse continue;
        const begin = std.mem.lastIndexOfAny(u8, line[0..end], " *").? + 1;
        names.append(b.allocator, line[begin..end]) catch @panic("OOM");
    };
    names.appendSlice(b.allocator, &.{ "sotto_web_open", "sotto_web_render" }) catch @panic("OOM");
    return names.items;
}

fn exists(b: *std.Build, path: []const u8) bool {
    std.Io.Dir.cwd().access(b.graph.io, b.fmt("{f}/{s}", .{ b.root, path }), .{}) catch return false;
    return true;
}

// Is there an FFmpeg for this target? If not, the build says how to make one, instead of a missing header in every file.
fn hasFfmpeg(b: *std.Build, step: *std.Build.Step, o: Options, name: []const u8) bool {
    if (o.ffmpeg != .src_path) return true; // given with -Dffmpeg
    b.dependOnDirectoryContents(b.path("vendor/ffmpeg")); // zig remembers the answer until one of these two folders changes
    if (exists(b, "vendor/ffmpeg/out")) b.dependOnDirectoryContents(b.path("vendor/ffmpeg/out"));
    if (!exists(b, b.fmt("vendor/ffmpeg/out/{s}", .{name}))) {
        step.dependOn(&b.addFail(b.fmt("FFmpeg is not built for this target yet. Run this once: tools/ffmpeg.sh {s}", .{name})).step);
        return false;
    }
    return true;
}

// The static and the shared library, the header, libaeffmpeg beside them, and sotto-cli.
fn installNative(b: *std.Build, target: std.Build.ResolvedTarget, o: Options, name: []const u8) void {
    const t = target.result;
    const install = b.getInstallStep();
    if (!hasFfmpeg(b, install, o, name)) return;
    if (t.abi.isAndroid() and t.cpu.arch == .arm) return withNdk(b, t, o);

    // Put together by hand: zig would write the cache folder of this computer into the names of the files in it.
    const all = units(b, t, o);
    const archive = b.addSystemCommand(&.{ b.graph.zig_exe, "ar", "rcsD" });
    const static = archive.addOutputFileArg("libsotto.a");
    for (all, 0..) |unit, i| {
        const object = b.addObject(.{ .name = std.fs.path.stem(unit.file), .root_module = module(b, target, o, false, all[i .. i + 1]) });
        useNdk(b, object, o);
        archive.addArtifactArg(object);
    }
    install.dependOn(&b.addInstallFile(static, if (t.os.tag == .windows) "lib/sotto-static.lib" else "lib/libsotto.a").step);
    install.dependOn(&b.addInstallFile(b.path("include/sotto.h"), "include/sotto.h").step);

    const shared = sharedLibrary(b, module(b, target, o, false, all), o);
    b.installArtifact(shared);
    const ffmpeg_file = switch (t.os.tag) {
        .windows => "aeffmpeg.dll",
        .macos => "libaeffmpeg.dylib",
        else => "libaeffmpeg.so",
    };
    const beside = b.fmt("{s}/{s}", .{ if (t.os.tag == .windows) "bin" else "lib", ffmpeg_file });
    install.dependOn(&b.addInstallFile(o.ffmpeg.path(b, b.fmt("lib/{s}", .{ffmpeg_file})), beside).step);

    const with_symbols = sharedLibrary(b, module(b, target, o, true, all), o);
    const symbols = b.addInstallArtifact(with_symbols, .{ .dest_dir = .{ .override = .{ .custom = "symbols" } } });
    b.step("symbols", "The shared library with debug information, for reading crash reports").dependOn(&symbols.step);

    if (t.abi.isAndroid()) return;
    const cli = b.createModule(.{ .target = target, .optimize = o.optimize, .link_libc = true, .strip = true });
    cli.addCSourceFile(.{
        .file = b.path("tools/sotto-cli.c"),
        .flags = &.{ "-std=gnu11", "-Wall", "-Wextra", "-Wshadow", "-Werror", "-Wno-deprecated-declarations" },
    });
    // linkLibrary would write the cache folder of this computer into the program.
    cli.addObjectFile(if (t.os.tag == .windows) shared.getEmittedImplib() else shared.getEmittedBin());
    if (t.os.tag != .windows) cli.addRPathSpecial(if (t.os.tag == .macos) "@loader_path/../lib" else "$ORIGIN/../lib");
    b.installArtifact(b.addExecutable(.{ .name = "sotto-cli", .root_module = cli }));
}

const web_features = "generic+atomics+bulk_memory+mutable_globals+nontrapping_fptoint+sign_ext+simd128";

// sotto.wasm for a Worker, and FFmpeg as a module of its own in the same memory: see bindings/web/SOUND.md.
fn addWeb(b: *std.Build, native: Options) void {
    const step = b.step("wasm", "sotto.wasm and aeffmpeg.wasm, for web pages");
    var o = native;
    o.http = false;
    o.ffmpeg = b.path("vendor/ffmpeg/out/wasm32");
    if (!hasFfmpeg(b, step, o, "wasm32")) return;

    const query = std.Target.Query.parse(.{ .arch_os_abi = "wasm32-wasi", .cpu_features = web_features }) catch unreachable;
    const target = b.resolveTargetQuery(query);
    const objects = b.addLibrary(.{ .name = "sotto-wasm32", .linkage = .static, .root_module = module(b, target, o, false, units(b, target.result, o)) });
    withoutSystem(objects.root_module);
    const link = b.addSystemCommand(&.{"bash"});
    link.addFileArg(b.path("tools/link_web.sh"));
    const program = link.addOutputFileArg("sotto.wasm");
    link.addArtifactArg(objects);
    for (exported(b)) |function| link.addArg(b.fmt("-Wl,--export={s}", .{function}));
    step.dependOn(&b.addInstallFile(program, "wasm32/sotto.wasm").step);
    step.dependOn(&b.addInstallFile(o.ffmpeg.path(b, "lib/aeffmpeg.wasm"), "wasm32/aeffmpeg.wasm").step);
}

fn withoutSystem(m: *std.Build.Module) void {
    m.addCMacro("AE_NO_THREADS", "1");
    m.addCMacro("AE_NO_FILES", "1");
}

// Whether the library can make requests itself there: with libcurl, or with WinHTTP on Windows.
fn ownHttp(t: std.Target) bool {
    return t.os.tag == .windows or t.os.tag == .macos or (t.os.tag == .linux and !t.abi.isAndroid());
}

// Compiles every file for every platform, without linking: that would need the FFmpeg of each. Its headers are nearly the same everywhere.
fn addCheck(b: *std.Build, native: Options, name: []const u8) void {
    const step = b.step("check", "Compile the library for every platform");
    if (!hasFfmpeg(b, step, native, name)) return;
    const everywhere = [_][]const u8{
        "x86_64-linux-gnu", "aarch64-linux-gnu", "arm-linux-gnueabihf", "x86_64-windows-gnu", "aarch64-macos", "x86_64-macos", "wasm32-wasi",
    };
    const with_ndk = [_][]const u8{ "aarch64-linux-android.24", "x86_64-linux-android.24" };
    for (everywhere ++ with_ndk) |triple| {
        const target = b.resolveTargetQuery(std.Target.Query.parse(.{ .arch_os_abi = triple }) catch unreachable);
        const t = target.result;
        if (t.abi.isAndroid() and native.ndk == null) continue;
        const o: Options = .{ .optimize = native.optimize, .http = ownHttp(t), .ffmpeg = native.ffmpeg, .ndk = native.ndk };
        const lib = b.addLibrary(.{ .name = b.fmt("sotto-{s}", .{triple}), .linkage = .static, .root_module = module(b, target, o, false, units(b, t, o)) });
        if (t.cpu.arch.isWasm()) withoutSystem(lib.root_module);
        useNdk(b, lib, o);
        step.dependOn(&lib.step);
    }
}

pub fn build(b: *std.Build) void {
    // Without -Dcpu, x86-64 builds run on any processor.
    const target = b.standardTargetOptions(.{ .default_target = .{ .cpu_model = .baseline } });
    const t = target.result;
    const name = if (!t.abi.isAndroid()) b.fmt("{s}-{s}", .{ @tagName(t.os.tag), @tagName(t.cpu.arch) }) else switch (t.cpu.arch) {
        .aarch64 => "android-arm64",
        .arm => "android-armv7",
        else => "android-x86_64",
    };
    const optimize = b.option(std.builtin.OptimizeMode, "optimize", "debug, safe, fast or small (default: fast)") orelse .fast;
    const http = b.option(bool, "http", "make requests with the library of the system (default: on Linux, macOS and Windows)") orelse ownHttp(t);
    const ffmpeg = b.option([]const u8, "ffmpeg", "folder with include and lib of an FFmpeg built by tools/ffmpeg.sh");
    const ndk = b.option([]const u8, "ndk", "folder of the Android NDK (default: ANDROID_NDK_HOME)");
    const o: Options = .{
        .optimize = optimize,
        .http = http,
        .ffmpeg = if (ffmpeg) |folder| .{ .cwd_relative = folder } else b.path(b.fmt("vendor/ffmpeg/out/{s}", .{name})),
        .ndk = ndk orelse b.graph.environ_map.get("ANDROID_NDK_HOME"),
    };
    installNative(b, target, o, name);
    addWeb(b, o);
    addCheck(b, o, name);
}
