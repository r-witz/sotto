//! Puts the files of `assets` into the program, and FFmpeg next to it. On Windows, the program also gets its icon.
use std::path::{Path, PathBuf};
use std::{env, fs};

fn main() {
    embed_assets();
    copy_ffmpeg();
    embed_icon();
}

/// Writes a function that finds an asset by its path.
fn embed_assets() {
    let root = PathBuf::from(env::var("CARGO_MANIFEST_DIR").unwrap()).join("assets");
    println!("cargo::rerun-if-changed=assets");
    let mut files = Vec::new();
    collect(&root, &mut files);
    files.sort();
    let mut code = String::from("pub fn find(path: &str) -> Option<&'static [u8]> {\n    Some(match path {\n");
    for file in &files {
        let name = file.strip_prefix(&root).unwrap().to_str().unwrap().replace('\\', "/");
        // Relative to this package, so that the program does not contain the path of the folder it was built in.
        code += &format!("        {name:?} => include_bytes!(concat!(env!(\"CARGO_MANIFEST_DIR\"), \"/assets/{name}\")),\n");
    }
    code += "        _ => return None,\n    })\n}\n";
    code += &format!("pub const FONTS: &[&str] = &{:?};\n", names(&files, &root, "ttf"));
    fs::write(Path::new(&env::var("OUT_DIR").unwrap()).join("assets.rs"), code).unwrap();
}

fn collect(folder: &Path, files: &mut Vec<PathBuf>) {
    for entry in fs::read_dir(folder).unwrap() {
        let path = entry.unwrap().path();
        if path.is_dir() {
            // The app icon belongs to the package, not to the program.
            if path.file_name().is_some_and(|name| name != "app-icon") {
                collect(&path, files);
            }
        } else if path.extension().is_some_and(|extension| extension != "txt") {
            files.push(path);
        }
    }
}

fn names(files: &[PathBuf], root: &Path, extension: &str) -> Vec<String> {
    let fits = |file: &&PathBuf| file.extension().is_some_and(|e| e == extension);
    files.iter().filter(fits).map(|file| file.strip_prefix(root).unwrap().to_str().unwrap().replace('\\', "/")).collect()
}

/// The library decodes music with FFmpeg, which is a separate shared library because of its licence. Published programs find it in their own folder.
fn copy_ffmpeg() {
    let system = env::var("CARGO_CFG_TARGET_OS").unwrap();
    match system.as_str() {
        "linux" => println!("cargo::rustc-link-arg-bins=-Wl,-rpath,$ORIGIN"),
        "macos" => println!("cargo::rustc-link-arg-bins=-Wl,-rpath,@executable_path/../Frameworks"),
        _ => {}
    }
    println!("cargo::rerun-if-env-changed=DEP_SOTTO_FFMPEG");
    let Some(library) = env::var_os("DEP_SOTTO_FFMPEG").map(PathBuf::from) else { return };
    // The programs are next to the folder "build", in which OUT_DIR is.
    let out = PathBuf::from(env::var("OUT_DIR").unwrap());
    let target = out.ancestors().skip_while(|folder| !folder.ends_with("build")).nth(1).unwrap();
    fs::copy(&library, target.join(library.file_name().unwrap())).unwrap();
}

/// Gives sotto.exe its icon and its version.
fn embed_icon() {
    if env::var("CARGO_CFG_TARGET_OS").unwrap() != "windows" {
        return;
    }
    println!("cargo::rerun-if-changed=packaging/windows/sotto.rc");
    let version = env::var("CARGO_PKG_VERSION").unwrap();
    let numbers = version.replace('.', ",");
    // In a file, because every resource compiler wants other quotes around a text on its command line.
    let out = env::var("OUT_DIR").unwrap();
    fs::write(Path::new(&out).join("version.h"), format!("#define VERSION \"{version}\"\n#define VERSION_NUMBERS {numbers},0\n")).unwrap();
    embed_resource::compile("packaging/windows/sotto.rc", embed_resource::ParamsIncludeDirs([out])).manifest_required().unwrap();
}
