//! What is on Home.
use crate::music::{Music, Thing};
use crate::router::Route;
use crate::shared::texts;
use gpui::App;
use sotto::{AlbumId, Filter, Item, Section, Sort};

/// The most pins there can be, and the most covers in a section.
pub const PINS: usize = 9;
const WIDEST: u32 = 7;

pub struct Content {
    pub pins: Vec<Thing>,
    /// What was played, the latest first, without what is pinned and what plays now.
    pub recent: Vec<Thing>,
    /// Albums of the library, for a user who has played nothing yet.
    pub first: Vec<Thing>,
    pub artists: Vec<Thing>,
    /// All four sections in the order of the user, also those that are hidden or empty.
    pub parts: Vec<Part>,
}

pub struct Part {
    pub section: Section,
    pub shown: bool,
    pub things: Vec<Thing>,
}

impl Content {
    pub fn read(cx: &App) -> Self {
        let library = Music::library(cx);
        let playing = Music::playing(cx).and_then(|playing| playing.album).map(Item::Album);
        let pins = Thing::read(library.pins().iter(), cx);
        // One more than there can be rows, because one may be left out.
        let recent = Thing::read(library.recent(PINS as u32 + 1).iter().filter(|item| Some(*item) != playing), cx);
        let section = |section| Thing::read(library.home(section, WIDEST).iter(), cx);
        let new = pins.is_empty() && recent.is_empty();
        Self {
            first: if new { some_albums(cx) } else { Vec::new() },
            artists: if new { section(Section::ARTISTS) } else { Vec::new() },
            parts: library.home_order().into_iter().map(|(id, shown)| Part { section: id, shown, things: section(id) }).collect(),
            pins,
            recent,
        }
    }

    /// Nothing is pinned and nothing was played.
    pub fn is_new(&self) -> bool {
        self.pins.is_empty() && self.recent.is_empty()
    }

    /// Changes the place of a pin, or of a section among those that have something to show.
    pub fn move_pin(&mut self, from: usize, to: usize) {
        let pin = self.pins.remove(from);
        self.pins.insert(to, pin);
    }

    pub fn order(&self) -> [(Section, bool); 4] {
        std::array::from_fn(|at| self.parts.get(at).map_or((Section::ADDED, false), |part| (part.section, part.shown)))
    }
}

/// Five albums from all over the library, the same ones at every visit. Those that were added last have a section of their own.
fn some_albums(cx: &App) -> Vec<Thing> {
    let library = Music::library(cx);
    let all = library.list::<AlbumId>(Item::Everything, Sort::NAME, Filter::NONE, "");
    let new: Vec<Item> = library.home(Section::ADDED, WIDEST).iter().collect();
    let old: Vec<Item> = all.iter().map(|&album| Item::Album(album)).filter(|item| !new.contains(item)).collect();
    // A small library has nothing else.
    let from = if old.len() < 5 { new } else { old };
    let count = from.len().min(5);
    Thing::read((0..count).map(|at| from[at * from.len() / count]), cx)
}

/// The title of a section, and the page with everything that belongs to it.
pub fn title(section: Section) -> (&'static str, Option<Route>) {
    match section {
        Section::ADDED => (texts::home_recently_added(), Some(Route::Albums)),
        Section::PLAYLISTS => (texts::home_your_playlists(), Some(Route::Playlists)),
        Section::UNPLAYED => (texts::home_not_played_yet(), None),
        Section::ARTISTS => (texts::home_your_artists(), Some(Route::Artists)),
        _ => (texts::home_not_played_in_a_while(), None),
    }
}
