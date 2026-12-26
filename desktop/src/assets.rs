//! The icons, fonts and pictures inside the program.
use gpui::{App, AssetSource, SharedString};
use std::borrow::Cow;

mod embedded {
    include!(concat!(env!("OUT_DIR"), "/assets.rs"));
}

pub struct Assets;

impl AssetSource for Assets {
    fn load(&self, path: &str) -> gpui::Result<Option<Cow<'static, [u8]>>> {
        Ok(embedded::find(path).map(Cow::Borrowed))
    }
    /// Nothing in the app looks for assets it does not know.
    fn list(&self, _: &str) -> gpui::Result<Vec<SharedString>> {
        Ok(Vec::new())
    }
}

pub fn find(path: &str) -> &'static [u8] {
    embedded::find(path).unwrap_or_default()
}

pub fn load_fonts(cx: &App) {
    let fonts = embedded::FONTS.iter().map(|path| Cow::Borrowed(find(path))).collect();
    cx.text_system().add_fonts(fonts).expect("the fonts are part of the program");
}
