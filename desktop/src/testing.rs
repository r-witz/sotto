//! The whole app without a screen, for tests.
use crate::music::{Health, Music};
use crate::router::Route;
use crate::search::Search;
use crate::shell::{self, Shell};
use crate::theme::{Choice, Theme};
use crate::ui::Overlays;
use gpui::{TestAppContext, VisualTestContext};
use std::path::PathBuf;

/// A folder that goes away with the test.
pub struct Folder(PathBuf);
impl Folder {
    pub fn new(name: &str) -> Self {
        Self(std::env::temp_dir().join(format!("sotto-{name}-{}", std::process::id())))
    }
}
impl Drop for Folder {
    fn drop(&mut self) {
        let _ = std::fs::remove_dir_all(&self.0);
    }
}

/// The app on a page, with an empty library of its own.
pub fn app(route: Route, folder: &Folder) -> VisualTestContext {
    // Not the context of `gpui::test`: that one fails when another thread wakes the app, as the library does.
    let mut cx = TestAppContext::single();
    let data_folder = folder.0.clone();
    cx.update(|cx| {
        Theme::init(Choice::Dark, cx);
        let config = sotto::Config { data_folder, silent: true, ..Default::default() };
        assert!(Music::open(config, cx).is_ok(), "the library opens");
        // Otherwise the app begins with the question where the music is.
        assert!(Music::library(cx).use_files().is_ok(), "it plays files");
        shell::bind_keys(cx);
        Search::init(cx);
        Overlays::init(cx);
        Health::init(cx);
    });
    let (_, mut cx) = cx.add_window_view(|window, cx| Shell::new(route, window, cx));
    // Only an active window tells what gets the keyboard.
    cx.update(|window, _| window.activate_window());
    cx.run_until_parked();
    cx
}
