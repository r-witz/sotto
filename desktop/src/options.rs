//! Where the library is, and how a test opens the app at a certain page.
//!
//! The README lists the variables. They are for tests and development, so the app does not mention them.
use crate::theme::Choice;
use gpui::{Pixels, Size, px, size};
use std::env;
use std::path::PathBuf;

pub struct Options {
    /// The folder of the library.
    pub data: PathBuf,
    /// Keeps the tokens of servers in the keyring of the system. A library in a folder of its own, as in tests, keeps them there.
    pub keyring: bool,
    /// The folder for pictures that can be made again.
    pub cache: Option<PathBuf>,
    /// `library`, or `album/` and the start of a title.
    pub page: Option<String>,
    pub size: Option<Size<Pixels>>,
    pub theme: Option<Choice>,
    /// Plays without a sound card.
    pub silent: bool,
    /// Prints when the first frame was drawn, and other numbers.
    pub measure: bool,
}

impl Options {
    pub fn read() -> Self {
        let text = |name: &str| env::var(name).ok().filter(|value| !value.is_empty());
        let data = text("SOTTO_DATA").map(PathBuf::from);
        Self {
            cache: text("SOTTO_CACHE").map(PathBuf::from).or_else(|| data.is_none().then(|| folder(Kind::Cache))),
            keyring: data.is_none(),
            data: data.unwrap_or_else(|| folder(Kind::Data)),
            page: text("SOTTO_PAGE"),
            size: text("SOTTO_SIZE").and_then(|size| parse_size(&size)),
            theme: text("SOTTO_THEME").and_then(|theme| Choice::read(&theme)),
            silent: text("SOTTO_SILENT").is_some(),
            measure: text("SOTTO_MEASURE").is_some(),
        }
    }
}

fn parse_size(text: &str) -> Option<Size<Pixels>> {
    let (width, height) = text.split_once('x')?;
    Some(size(px(width.parse().ok()?), px(height.parse().ok()?)))
}

#[derive(Clone, Copy)]
enum Kind {
    Data,
    Cache,
}

/// The folder that the system has for this.
fn folder(kind: Kind) -> PathBuf {
    let from = |name: &str| env::var_os(name).map(PathBuf::from).filter(|path| path.is_absolute());
    let home = || from(if cfg!(windows) { "USERPROFILE" } else { "HOME" }).unwrap_or_default();
    if cfg!(target_os = "macos") {
        return home().join(match kind {
            Kind::Data => "Library/Application Support/Sotto",
            Kind::Cache => "Library/Caches/Sotto",
        });
    }
    if cfg!(windows) {
        let local = from("LOCALAPPDATA").unwrap_or_else(|| home().join("AppData/Local"));
        return local.join(match kind {
            Kind::Data => "Sotto",
            Kind::Cache => "Sotto/Cache",
        });
    }
    match kind {
        Kind::Data => from("XDG_DATA_HOME").unwrap_or_else(|| home().join(".local/share")).join("sotto"),
        Kind::Cache => from("XDG_CACHE_HOME").unwrap_or_else(|| home().join(".cache")).join("sotto"),
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn reads_a_size() {
        assert_eq!(parse_size("1440x900"), Some(size(px(1440.), px(900.))));
        assert_eq!(parse_size("1440"), None);
        assert_eq!(parse_size("ax9"), None);
    }
}
