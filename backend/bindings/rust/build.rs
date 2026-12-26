//! Compiles the C sources of the library with clang, and puts FFmpeg's shared library where cargo finds it. FFmpeg itself is built by tools/ffmpeg.sh.
//!
//! Environment variables:
//!
//! - `CC`, `AR`: programs to use instead of clang, and instead of llvm-ar or ar
//! - `SOTTO_CFLAGS`: additional compiler flags, for example `-fsanitize=address`
//! - `SOTTO_FFMPEG`: the folder with FFmpeg's `include` and `lib`
use std::path::{Path, PathBuf};
use std::process::Command;
use std::sync::Mutex;
use std::{env, fs, thread};

fn main() {
    println!("cargo::rerun-if-changed=build.rs");
    if env::var_os("CARGO_CFG_MIRI").is_some() { return } // Miri cannot run C: tests/miri.rs contains a stand-in for the library
    let backend = Path::new(&env::var_os("CARGO_MANIFEST_DIR").unwrap()).join("../..").canonicalize().unwrap();
    let out = PathBuf::from(env::var_os("OUT_DIR").unwrap());
    let (os, arch) = (env::var("CARGO_CFG_TARGET_OS").unwrap(), env::var("CARGO_CFG_TARGET_ARCH").unwrap());
    for name in ["CC", "AR", "SOTTO_CFLAGS", "SOTTO_FFMPEG"] { println!("cargo::rerun-if-env-changed={name}") }
    for folder in [backend.join("src"), backend.join("include"), backend.join("build.zig")] {
        println!("cargo::rerun-if-changed={}", folder.display());
    }
    let ffmpeg = env::var_os("SOTTO_FFMPEG").map(PathBuf::from).unwrap_or_else(|| backend.join(format!("vendor/ffmpeg/out/{os}-{arch}")));
    let shared = match os.as_str() { "windows" => "aeffmpeg.dll", "macos" => "libaeffmpeg.dylib", _ => "libaeffmpeg.so" };
    if !ffmpeg.join("lib").join(shared).exists() { panic!("{} is missing: build it with tools/ffmpeg.sh, or say where it is with SOTTO_FFMPEG", ffmpeg.join("lib").join(shared).display()) }

    // The lists of files and flags are read from build.zig, so that they exist only once.
    let recipe = fs::read_to_string(backend.join("build.zig")).unwrap();
    let list = |name: &str| -> Vec<String> {
        let start = recipe.find(&format!("const {name} = ")).unwrap_or_else(|| panic!("build.zig has no {name}"));
        let text = &recipe[start..start + recipe[start..].find("};").unwrap()];
        text.split('"').skip(1).step_by(2).map(String::from).collect()
    };
    let (traps, more) = (list("traps"), env::var("SOTTO_CFLAGS").unwrap_or_default());
    let flags = |name: &str| -> Vec<String> { traps.iter().cloned().chain(list(name)).filter(|f| f != "-Werror").collect() };
    let (mut own, small) = (list("files"), [flags("flags"), list("small_flags")].concat());
    let http = match os.as_str() { "linux" | "macos" => Some("host_curl.c"), "windows" => Some("host_windows.c"), _ => None };
    own.extend(http.map(String::from));
    let sound = [flags("flags"), list("audio_flags").into_iter().filter(|f| f != "-Werror").collect()].concat();
    let groups = [(own, flags("flags")), (list("small_files"), small), (list("audio_files"), sound), (vec!["audio_miniaudio.c".into()], list("miniaudio_flags")),
        (vec!["color.c".into()], list("color_flags").into_iter().filter(|f| f != "-Werror").collect())];
    let sources = &backend.join("src");

    let clang = env::var("CC").unwrap_or("clang".into());
    let work = Mutex::new(groups.iter().flat_map(|(files, flags)| files.iter().map(move |file| (sources.join(file), flags))).enumerate().collect::<Vec<_>>());
    let objects = Mutex::new(Vec::new());
    let one = |(n, (file, flags)): (usize, (PathBuf, &Vec<String>))| {
        let object = out.join(format!("{n}.o"));
        let mut c = Command::new(&clang);
        c.args(["-c", "-O2", "-g1", "-fPIC"]).arg(format!("--target={}", env::var("TARGET").unwrap())).args(flags).args(more.split_whitespace());
        for folder in [backend.join("vendor"), ffmpeg.join("include")] { c.arg("-isystem").arg(folder); }
        // Keeps the paths of the build machine out of the program.
        for hidden in [backend.as_path(), ffmpeg.as_path()] { c.arg(format!("-ffile-prefix-map={}=.", hidden.display())); }
        if http.is_some() { c.arg("-DSO_CURL=1"); }
        let done = c.arg("-o").arg(&object).arg(&file).status().unwrap_or_else(|e| panic!("{clang} cannot be started ({e}): install it, or name another one with CC"));
        assert!(done.success(), "{} was not compiled", file.display());
        objects.lock().unwrap().push(object);
    };
    thread::scope(|s| for _ in 0..env::var("NUM_JOBS").ok().and_then(|n| n.parse().ok()).unwrap_or(1) {
        s.spawn(|| loop { let Some(job) = work.lock().unwrap().pop() else { break }; one(job) });
    });

    let library = out.join(if os == "windows" { "sotto_c.lib" } else { "libsotto_c.a" });
    let _ = fs::remove_file(&library);
    let ars = env::var("AR").map(|ar| vec![ar]).unwrap_or(vec!["llvm-ar".into(), "ar".into()]);
    let packed = ars.iter().any(|ar| Command::new(ar).arg("rcs").arg(&library).args(objects.lock().unwrap().iter()).status().is_ok_and(|s| s.success()));
    assert!(packed, "no archiver: tried {ars:?}, name one with AR");

    // `cargo run` and `cargo test` look for the shared library here. A finished program needs it in its own folder.
    fs::copy(ffmpeg.join("lib").join(shared), out.join(shared)).unwrap();
    println!("cargo::rustc-link-search=native={}", out.display());
    if os == "windows" { println!("cargo::rustc-link-search=native={}", ffmpeg.join("lib").display()) }
    println!("cargo::rustc-link-lib=static=sotto_c");
    println!("cargo::rustc-link-lib=dylib=aeffmpeg");
    for system in match os.as_str() { "windows" => &["bcrypt", "ole32", "winhttp"][..], "linux" => &["m", "dl", "pthread"], _ => &[] } { println!("cargo::rustc-link-lib=dylib={system}") }
    println!("cargo::metadata=ffmpeg={}", ffmpeg.join("lib").join(shared).display());
}
