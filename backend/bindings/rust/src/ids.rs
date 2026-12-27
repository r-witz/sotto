//! Ids and constants. Each kind of id has its own type, so that an album cannot be passed where a track is expected.
use crate::sys;
use std::fmt;
use std::num::NonZeroU32;

macro_rules! ids { ($($(#[$about:meta])* $name:ident),* $(,)?) => { $(
    $(#[$about])*
    #[derive(Clone, Copy, PartialEq, Eq, Hash, PartialOrd, Ord, Debug)]
    #[repr(transparent)]
    pub struct $name(NonZeroU32);
    impl $name {
        /// The id as a number, for storing it. It is the same after a restart.
        pub const fn get(self) -> u32 { self.0.get() }
        /// The id for a stored number, or `None` for 0. An unknown id does no harm: it finds nothing.
        pub const fn new(number: u32) -> Option<Self> { match NonZeroU32::new(number) { Some(n) => Some(Self(n)), None => None } }
    }
)* } }
ids! {
    /// A track.
    TrackId,
    /// An album.
    AlbumId,
    /// An artist.
    ArtistId,
    /// A playlist.
    PlaylistId,
    /// A family of genres. Its number is the same in every library, so an app can translate the name.
    GenreId,
    /// The first year of a decade, for example 1990. 1 stands for everything before 1970.
    DecadeId,
    /// A picture of an album, an artist or a playlist.
    CoverId,
    /// An entry of the queue. It differs from the track, because a track can be in the queue twice.
    EntryId,
    /// A change that [`undo`](crate::Sotto::undo) can take back. Only the last 32 changes can be undone.
    Change,
}
impl PlaylistId {
    /// The playlist of liked tracks. It always exists and cannot be renamed or deleted.
    pub const LIKED: Self = Self(NonZeroU32::new(sys::SOTTO_LIKED).unwrap());
}

/// Something in the library, of any kind.
#[derive(Clone, Copy, PartialEq, Eq, Hash, Debug)]
#[allow(missing_docs)]
pub enum Item { Track(TrackId), Album(AlbumId), Artist(ArtistId), Playlist(PlaylistId), Genre(GenreId), Decade(DecadeId), /** The whole library. */ Everything }

macro_rules! items { ($($kind:ident $id:ident $raw:ident),*) => {
    impl Item {
        pub(crate) fn raw(self) -> (u32, u32) { match self { $(Item::$kind(id) => (sys::$raw, id.get()),)* Item::Everything => (sys::SOTTO_EVERYTHING, 0) } }
        pub(crate) fn from_raw(kind: u32, id: u32) -> Option<Item> { match kind { $(sys::$raw => $id::new(id).map(Item::$kind),)* sys::SOTTO_EVERYTHING => Some(Item::Everything), _ => None } }
    }
    $(impl From<$id> for Item { fn from(id: $id) -> Item { Item::$kind(id) } })*
} }
items!(Track TrackId SOTTO_TRACK, Album AlbumId SOTTO_ALBUM, Artist ArtistId SOTTO_ARTIST, Playlist PlaylistId SOTTO_PLAYLIST, Genre GenreId SOTTO_GENRE, Decade DecadeId SOTTO_DECADE);
impl Item { pub(crate) fn raw_of(item: Option<Item>) -> (u32, u32) { item.map_or((sys::SOTTO_NOTHING, 0), Item::raw) } }

macro_rules! numbers { ($($(#[$about:meta])* $name:ident($raw:ty) { $($value:ident = $c:ident),* $(,)? })*) => { $(
    $(#[$about])*
    #[derive(Clone, Copy, PartialEq, Eq, Hash)]
    pub struct $name(pub(crate) $raw);
    #[allow(missing_docs)]
    impl $name { $(pub const $value: Self = Self(sys::$c);)* }
    impl fmt::Debug for $name {
        fn fmt(&self, f: &mut fmt::Formatter) -> fmt::Result { match self.0 { $(sys::$c => f.write_str(stringify!($value)),)* other => write!(f, "{}({other})", stringify!($name)) } }
    }
)* } }
numbers! {
    /// Why something failed.
    Problem(i32) { BAD_ARGUMENT = SOTTO_BAD_ARGUMENT, NO_MEMORY = SOTTO_NO_MEMORY, NO_SPACE = SOTTO_NO_SPACE, NOT_FOUND = SOTTO_NOT_FOUND, NOT_ALLOWED = SOTTO_NOT_ALLOWED,
        BAD_FILE = SOTTO_BAD_FILE, NO_CONNECTION = SOTTO_NO_CONNECTION, SIGN_IN = SOTTO_SIGN_IN, SERVER = SOTTO_SERVER, NO_OUTPUT = SOTTO_NO_OUTPUT, IN_USE = SOTTO_IN_USE,
        NOT_SUPPORTED = SOTTO_NOT_SUPPORTED, NOT_TRUSTED = SOTTO_NOT_TRUSTED }
    /// Where the music comes from.
    Source(u32) { NONE = SOTTO_SOURCE_NONE, LOCAL = SOTTO_SOURCE_LOCAL, NAVIDROME = SOTTO_SOURCE_NAVIDROME, JELLYFIN = SOTTO_SOURCE_JELLYFIN, PLEX = SOTTO_SOURCE_PLEX,
        HIFI = SOTTO_SOURCE_HIFI }
    /// The format of a file. `Display` writes its usual name, for example "FLAC".
    Codec(u32) { UNKNOWN = SOTTO_CODEC_UNKNOWN, PCM = SOTTO_CODEC_PCM, FLAC = SOTTO_CODEC_FLAC, ALAC = SOTTO_CODEC_ALAC, WAVPACK = SOTTO_CODEC_WAVPACK, APE = SOTTO_CODEC_APE,
        DSD = SOTTO_CODEC_DSD, MP3 = SOTTO_CODEC_MP3, AAC = SOTTO_CODEC_AAC, VORBIS = SOTTO_CODEC_VORBIS, OPUS = SOTTO_CODEC_OPUS, WMA = SOTTO_CODEC_WMA, OTHER = SOTTO_CODEC_OTHER }
    /// The order of a list. `OWN` is the order of an album or a playlist, and newest first for the albums of an artist.
    Sort(u32) { OWN = SOTTO_SORT_OWN, ADDED = SOTTO_SORT_ADDED, NAME = SOTTO_SORT_NAME, ARTIST = SOTTO_SORT_ARTIST, YEAR = SOTTO_SORT_YEAR, COUNT = SOTTO_SORT_COUNT }
    /// Restricts a list. `HERE` keeps what is on this device, `HIRES` what has more than 16 bits and 48 kHz, or is DSD,
    /// `ALONE` tracks that belong to no album.
    Filter(u32) { NONE = SOTTO_FILTER_NONE, HERE = SOTTO_FILTER_HERE, HIRES = SOTTO_FILTER_HIRES, ALONE = SOTTO_FILTER_ALONE }
    /// What happens after the last track.
    Repeat(u32) { OFF = SOTTO_REPEAT_OFF, ALL = SOTTO_REPEAT_ALL, ONE = SOTTO_REPEAT_ONE }
    /// What an output is. `OTHER`: not known, which it always is outside Linux. `BUILT_IN`: a sound card in the computer. `SCREEN`: over HDMI or DisplayPort.
    OutputKind(u32) { OTHER = SOTTO_OUTPUT_OTHER, BUILT_IN = SOTTO_OUTPUT_BUILT_IN, USB = SOTTO_OUTPUT_USB, BLUETOOTH = SOTTO_OUTPUT_BLUETOOTH, SCREEN = SOTTO_OUTPUT_SCREEN }
    /// A section of the home page.
    Section(u32) { ADDED = SOTTO_HOME_ADDED, PLAYLISTS = SOTTO_HOME_PLAYLISTS, UNPLAYED = SOTTO_HOME_UNPLAYED, FORGOTTEN = SOTTO_HOME_FORGOTTEN, ARTISTS = SOTTO_HOME_ARTISTS }
}
impl fmt::Display for Problem {
    fn fmt(&self, f: &mut fmt::Formatter) -> fmt::Result {
        // SAFETY: gives a constant text for any number.
        f.write_str(unsafe { crate::text(sys::sotto_problem_text(self.0)) })
    }
}
impl std::error::Error for Problem {}
impl fmt::Display for Codec {
    fn fmt(&self, f: &mut fmt::Formatter) -> fmt::Result {
        // SAFETY: gives a constant text for any number.
        f.write_str(unsafe { crate::text(sys::sotto_codec_name(self.0)) })
    }
}
pub(crate) fn check(answer: i32) -> Result<(), Problem> { if answer < 0 { Err(Problem(answer)) } else { Ok(()) } }
