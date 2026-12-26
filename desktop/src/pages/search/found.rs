//! What a search found, sorted into the parts of the page.
use crate::music::Music;
use crate::shared::texts;
use gpui::App;
use sotto::{AlbumId, ArtistId, Filter, Item, PlaylistId, Sort, TrackId};

/// How many tracks stand next to the best match.
const BESIDE: usize = 6;
/// How many of each kind the library looks for: all together, or when only one kind is shown.
const SOME: u32 = 50;
const MANY: u32 = 500;

/// The parts of the page. The first one stands for all of them.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Part {
    All,
    Tracks,
    Albums,
    Artists,
    Playlists,
    Lyrics,
}

impl Part {
    pub const ALL: [Part; 6] = [Part::All, Part::Tracks, Part::Albums, Part::Artists, Part::Playlists, Part::Lyrics];

    pub fn name(self) -> &'static str {
        match self {
            Part::All => texts::search_all(),
            Part::Tracks => texts::search_tracks(),
            Part::Albums => texts::search_albums(),
            Part::Artists => texts::search_artists(),
            Part::Playlists => texts::search_playlists(),
            Part::Lyrics => texts::search_lyrics(),
        }
    }
}

/// Lyrics that match: the track, the line, and when it is sung in milliseconds.
pub type Line = (TrackId, String, Option<u32>);

#[derive(Default)]
pub struct Found {
    pub best: Option<Item>,
    pub tracks: Vec<TrackId>,
    pub albums: Vec<AlbumId>,
    pub artists: Vec<ArtistId>,
    pub playlists: Vec<PlaylistId>,
    /// How many of the tracks each playlist holds. 0 when it was found by its name.
    pub matches: Vec<u32>,
    pub lines: Vec<Line>,
}

impl Found {
    pub fn search(words: &str, part: Part, cx: &App) -> Self {
        let library = Music::library(cx);
        let results = library.search(words, if part == Part::All { SOME } else { MANY });
        let lines = results.lyrics().iter().zip(results.found_lines()).map(|(&track, (line, start))| (track, line.to_owned(), start));
        let mut found = Self {
            best: results.best(),
            tracks: results.tracks().to_vec(),
            albums: results.albums().to_vec(),
            artists: results.artists().to_vec(),
            playlists: results.playlists().to_vec(),
            matches: results.matches().to_vec(),
            lines: lines.collect(),
        };
        // Next to the best match there is room for more of its tracks.
        if let Some(best) = found.best.filter(|_| part == Part::All && found.tracks.len() < BESIDE) {
            let more = library.list::<TrackId>(best, Sort::OWN, Filter::NONE, "");
            let more: Vec<TrackId> = more.iter().copied().filter(|track| !found.tracks.contains(track)).take(BESIDE - found.tracks.len()).collect();
            found.tracks.extend(more);
        }
        found
    }

    /// The parts that have something, with the one for all in front. Empty when nothing was found.
    pub fn parts(&self) -> Vec<Part> {
        let counts = [self.tracks.len(), self.albums.len(), self.artists.len(), self.playlists.len(), self.lines.len()];
        let some: Vec<Part> = Part::ALL[1..].iter().zip(counts).filter(|(_, count)| *count > 0).map(|(&part, _)| part).collect();
        if some.is_empty() { some } else { std::iter::once(Part::All).chain(some).collect() }
    }

    /// Leaves out what stands at the top already, and what does not fit next to it.
    pub fn arrange(&mut self, part: Part) {
        if part != Part::All {
            self.best = None;
            return;
        }
        self.tracks.truncate(BESIDE);
        match self.best {
            Some(Item::Album(best)) => self.albums.retain(|&album| album != best),
            Some(Item::Artist(best)) => self.artists.retain(|&artist| artist != best),
            Some(Item::Playlist(best)) => {
                let keep: Vec<bool> = self.playlists.iter().map(|&playlist| playlist != best).collect();
                let mut kept = keep.iter();
                self.playlists.retain(|_| *kept.next().unwrap_or(&true));
                let mut kept = keep.iter();
                self.matches.retain(|_| *kept.next().unwrap_or(&true));
            }
            _ => {}
        }
    }

    /// Whether a page was among the results.
    pub fn holds(&self, item: Item) -> bool {
        match item {
            Item::Album(album) => self.albums.contains(&album) || self.best == Some(item),
            Item::Artist(artist) => self.artists.contains(&artist) || self.best == Some(item),
            Item::Playlist(playlist) => self.playlists.contains(&playlist) || self.best == Some(item),
            _ => false,
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn found() -> Found {
        let (album, other) = (AlbumId::new(1).unwrap(), AlbumId::new(2).unwrap());
        let tracks = (1..=9).filter_map(TrackId::new).collect();
        Found { best: Some(Item::Album(album)), albums: vec![album, other], tracks, ..Found::default() }
    }

    #[test]
    fn only_parts_with_something_get_a_word() {
        assert_eq!(found().parts(), [Part::All, Part::Tracks, Part::Albums]);
        assert!(Found::default().parts().is_empty());
    }

    #[test]
    fn the_best_match_is_not_shown_twice() {
        let mut all = found();
        all.arrange(Part::All);
        assert_eq!((all.albums.len(), all.tracks.len()), (1, BESIDE));
        assert!(all.holds(Item::Album(AlbumId::new(1).unwrap())));
        let mut albums = found();
        albums.arrange(Part::Albums);
        assert_eq!((albums.best, albums.albums.len()), (None, 2));
    }
}
