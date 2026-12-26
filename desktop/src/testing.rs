//! The whole app without a screen, for tests that press keys and click.
use crate::music::{Health, Music};
use crate::router::Route;
use crate::search::Search;
use crate::shell::{self, Shell};
use crate::theme::{Choice, Theme};
use crate::ui::Overlays;
use gpui::{App, Modifiers, MouseButton, MouseDownEvent, MouseUpEvent, Pixels, Point, TestAppContext, VisualTestContext};
use sotto::{Filter, Item, Sort, TrackId};
use std::path::PathBuf;
use std::time::Duration;

/// A folder that goes away with the test.
pub struct Folder(PathBuf);

impl Folder {
    /// Each test needs a `name` of its own, since they run at the same time.
    pub fn new(name: &str) -> Self {
        Self(std::env::temp_dir().join(format!("sotto-{name}-{}", std::process::id())))
    }
}

impl Drop for Folder {
    fn drop(&mut self) {
        let _ = std::fs::remove_dir_all(&self.0);
    }
}

/// Opens the app on a page, with an empty library of its own.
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
    wait(&mut cx, |cx| Music::library(cx).source().source == sotto::Source::LOCAL);
    cx
}

/// Puts this many tracks into the library, each by an artist of its own and on an album of its own.
pub fn music(count: usize, folder: &Folder, cx: &mut VisualTestContext) -> Vec<TrackId> {
    let place = folder.0.join("music");
    std::fs::create_dir_all(&place).expect("a folder for the music");
    for index in 1..=count {
        let tags = [("INAM", "Track"), ("IART", "Artist"), ("IPRD", "Album")].map(|(name, word)| (name, format!("{word} {index}")));
        std::fs::write(place.join(format!("{index}.wav")), silence(&tags)).expect("a file with music");
    }
    let tracks = |cx: &App| Music::library(cx).list::<TrackId>(Item::Everything, Sort::OWN, Filter::NONE, "").to_vec();
    cx.update(|_, cx| assert!(Music::library(cx).add_folder(&place).is_ok(), "the folder is read"));
    wait(cx, |cx| tracks(cx).len() == count);
    cx.update(|_, cx| tracks(cx))
}

/// Clicks twice, as fast as a double click has to be.
pub fn double_click(position: Point<Pixels>, cx: &mut VisualTestContext) {
    cx.simulate_mouse_move(position, None, Modifiers::default());
    for click_count in 1..=2 {
        let (button, modifiers) = (MouseButton::Left, Modifiers::default());
        cx.simulate_event(MouseDownEvent { position, modifiers, button, click_count, first_mouse: false });
        cx.simulate_event(MouseUpEvent { position, modifiers, button, click_count });
    }
}

/// A WAV file of one second without a sound.
fn silence(tags: &[(&str, String)]) -> Vec<u8> {
    const RATE: u32 = 8000;
    let part = |name: &str, content: &[u8]| {
        let mut part = [name.as_bytes(), &(content.len() as u32).to_le_bytes(), content].concat();
        // Every part has an even length.
        part.resize(part.len().next_multiple_of(2), 0);
        part
    };
    // Whole numbers without compression, one channel, two bytes for each of its values.
    let format = [&[1, 0, 1, 0], &RATE.to_le_bytes()[..], &(RATE * 2).to_le_bytes(), &[2, 0, 16, 0]].concat();
    let tags: Vec<u8> = tags.iter().flat_map(|(name, text)| part(name, format!("{text}\0").as_bytes())).collect();
    let parts = [part("fmt ", &format), part("LIST", &[b"INFO", &tags[..]].concat()), part("data", &vec![0; RATE as usize * 2])].concat();
    part("RIFF", &[b"WAVE", &parts[..]].concat())
}

/// Lets the app work until something is so. The library does its part on threads of its own.
pub fn wait(cx: &mut VisualTestContext, done: impl Fn(&App) -> bool) {
    for _ in 0..1000 {
        cx.run_until_parked();
        if cx.update(|_, cx| done(cx)) {
            return;
        }
        std::thread::sleep(Duration::from_millis(5));
    }
    panic!("it did not happen within five seconds");
}
