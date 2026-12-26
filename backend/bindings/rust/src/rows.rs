//! The rows of tracks, albums, artists, playlists and genres.
//!
//! A row wraps the struct that the C library filled, and its methods read from that. So getting a thousand rows copies no text.
use crate::ids::*;
use crate::{Library, sys, text};
use std::marker::PhantomData;

/// The format of a file.
#[derive(Clone, Copy, PartialEq, Debug)]
pub struct Format {
    /// The codec.
    pub codec: Codec,
    /// The sample rate in Hz. For DSD it is the rate of its single bits, for example 2822400.
    pub rate: u32,
    /// Bits per sample, or 0 for lossy formats.
    pub bits: u32,
    /// The number of channels.
    pub channels: u32,
    /// The average bit rate, or 0 when unknown.
    pub kbps: u32,
    /// Whether the format is lossless.
    pub lossless: bool,
}
impl From<sys::sotto_format> for Format {
    fn from(f: sys::sotto_format) -> Self { Format { codec: Codec(f.codec), rate: f.rate, bits: f.bits, channels: f.channels, kbps: f.kbps, lossless: f.lossless != 0 } }
}

macro_rules! field {
    ($raw:expr, text) => { text($raw) };
    ($raw:expr, yes) => { $raw != 0 };
    ($raw:expr, format) => { Format::from($raw) };
    ($raw:expr, $id:ident) => { $id::new($raw) };
    ($raw:expr, ($number:ty)) => { $raw };
}
macro_rules! kind { (text) => { &'l str }; (yes) => { bool }; (format) => { Format }; (($number:ty)) => { $number }; ($id:ident) => { Option<$id> } }
macro_rules! rows { ($($(#[$about:meta])* $name:ident($raw:ident) { $($field:ident: $kind:tt $what:literal),* $(,)? })*) => { $(
    $(#[$about])*
    #[derive(Clone, Copy)]
    #[repr(transparent)]
    pub struct $name<'l>(pub(crate) sys::$raw, PhantomData<&'l str>);
    // SAFETY: it holds numbers, and pointers to texts that do not change during 'l.
    unsafe impl Send for $name<'_> {}
    // SAFETY: as above.
    unsafe impl Sync for $name<'_> {}
    impl<'l> $name<'l> {
        $(#[doc = $what] #[allow(unused_unsafe)] pub fn $field(&self) -> kind!($kind) {
            // SAFETY: the library filled this row, and its texts stay at the same address during 'l: see Library.
            unsafe { field!(self.0.$field, $kind) }
        })*
    }
    impl std::fmt::Debug for $name<'_> {
        fn fmt(&self, f: &mut std::fmt::Formatter) -> std::fmt::Result { f.debug_struct(stringify!($name))$(.field(stringify!($field), &self.$field()))*.finish() }
    }
)* } }
rows! {
    /// A track.
    Track(sotto_track) {
        album: AlbumId "The album, or `None` if it belongs to none.",
        artist: ArtistId "The artist, or `None` if it is by several.",
        cover: CoverId "Its picture.",
        title: text "The title, or the name of the file if it has none. Never empty.",
        artist_name: text "The artist as written in the file, for example \"A feat. B\".",
        album_title: text "The title of the album, or \"\" if it belongs to none.",
        length: (u32) "The length in milliseconds.",
        disc: (u32) "The number of the disc, or 0 if unknown.",
        number: (u32) "The number on the disc, or 0 if unknown.",
        year: (u32) "The year, or 0 if unknown.",
        plays: (u32) "How often it was played.",
        liked: yes "Whether it is liked.",
        here: yes "Whether it is on this device.",
        gone: yes "Whether its file is missing. It is kept because it is liked, in a playlist or in the queue.",
        format: format "The format of the file.",
    }
    /// An album.
    Album(sotto_album) {
        artist: ArtistId "The artist, or `None` if it is by several or nobody knows: see [`several_artists`](Album::several_artists).",
        cover: CoverId "Its picture.",
        title: text "Its title.",
        artist_name: text "The name of the artist, or \"\" without one.",
        several_artists: yes "Whether it is by several, and the app writes \"Various artists\". If not, an album without an artist has an unknown one.",
        genre: text "The first genre, as written in the files, or \"\".",
        label: text "The record label, or \"\".",
        year: (u32) "The year, or 0 if unknown.",
        tracks: (u32) "The number of tracks.",
        discs: (u32) "The number of discs.",
        length: (u64) "The length of all tracks in milliseconds.",
        added: (i64) "When it was added to the library, in seconds since 1970.",
        liked: yes "Whether it is liked.",
        here: yes "Whether it is on this device.",
        format: format "The format of most of its tracks.",
    }
    /// An artist.
    Artist(sotto_artist) {
        cover: CoverId "A picture of them, or the cover of an album.",
        name: text "The name.",
        genres: text "The main genres, for example \"Slowcore, Americana\".",
        albums: (u32) "The number of albums.",
        tracks: (u32) "The number of tracks.",
    }
    /// A playlist.
    Playlist(sotto_playlist) {
        title: text "The title, or \"\" for the liked tracks, which the app names itself.",
        tracks: (u32) "The number of tracks.",
        length: (u64) "The length of all tracks in milliseconds.",
        can_edit: yes "Whether the user may change it.",
    }
    /// A genre or a decade.
    Tile(sotto_tile) {
        name: text "The name in English, for example \"1990s\", or \"\" for everything before 1970.",
        albums: (u32) "The number of albums.",
        cover: CoverId "The cover of one of its albums.",
    }
    /// A short row of any kind, for lists that mix kinds.
    Row(sotto_row) {
        cover: CoverId "Its picture.",
        count: (u32) "The albums of an artist, genre or decade, or the tracks of an album or playlist. 0 for a track.",
        title: text "The title, or \"\" for the liked tracks and for everything before 1970, which the app names itself.",
        subtitle: text "The artist of a track or album, otherwise \"\".",
        several_artists: yes "Whether it is an album by several artists, as in [`Album`].",
        played: (i64) "When it was last played from, in seconds since 1970, for what is in [`recent`](Library::recent). 0 when not known.",
    }
}
impl Playlist<'_> {
    /// At most six different covers, in the order of the tracks.
    pub fn covers(&self) -> impl Iterator<Item = CoverId> + '_ { self.0.cover.iter().take(self.0.covers as usize).filter_map(|&id| CoverId::new(id)) }
}

/// An id that has a row.
pub trait Id: Copy + Into<Item> + crate::own::Id {
    /// The type of the row.
    type Row<'l>;
}
/// An id for which the library can find [similar](crate::Sotto::similar) items.
pub trait Alike: Id {}
impl Alike for AlbumId {}
impl Alike for ArtistId {}
macro_rules! get { ($($id:ident $row:ident $raw:ident $kind:ident $($get:ident $($extra:ident)?)?;)*) => { $(
    impl Id for $id { type Row<'l> = $row<'l>; }
    impl crate::own::Id for $id {
        const KIND: u32 = sys::$kind;
        type Raw = sys::$raw;
        unsafe fn get(s: *mut sys::sotto, ids: *const u32, count: u32, out: *mut sys::$raw) {
            // SAFETY: the caller passes count ids and room for as many rows.
            unsafe { get!(@call s, ids, count, out, sys::$kind $(, $get $(, $extra)?)?); }
        }
        fn there(raw: &sys::$raw) -> bool { raw.id != 0 }
    }
)* };
    (@call $s:ident, $ids:ident, $n:ident, $out:ident, $kind:path, $get:ident) => { sys::$get($s, $ids, $n, $out) };
    (@call $s:ident, $ids:ident, $n:ident, $out:ident, $kind:path, $get:ident, tile) => { sys::$get($s, $kind, $ids, $n, $out) };
}
get! {
    TrackId Track sotto_track SOTTO_TRACK sotto_get_tracks;
    AlbumId Album sotto_album SOTTO_ALBUM sotto_get_albums;
    ArtistId Artist sotto_artist SOTTO_ARTIST sotto_get_artists;
    PlaylistId Playlist sotto_playlist SOTTO_PLAYLIST sotto_get_playlists;
    GenreId Tile sotto_tile SOTTO_GENRE sotto_get_tiles tile;
    DecadeId Tile sotto_tile SOTTO_DECADE sotto_get_tiles tile;
}

/// The rows of a list of ids. Keep it and [fill](Library::fill) it again, so that drawing does not allocate memory.
pub struct Rows<'l, I: Id> { raw: Vec<<I as crate::own::Id>::Raw>, of: PhantomData<(&'l str, I)> }
// SAFETY: as for a single row.
unsafe impl<I: Id> Send for Rows<'_, I> {}
// SAFETY: as for a single row.
unsafe impl<I: Id> Sync for Rows<'_, I> {}
impl<I: Id> Default for Rows<'_, I> { fn default() -> Self { Rows { raw: Vec::new(), of: PhantomData } } }
impl<'l, I: Id> Rows<'l, I> {
    /// The number of ids that were requested.
    pub fn len(&self) -> usize { self.raw.len() }
    /// Whether no ids were requested.
    pub fn is_empty(&self) -> bool { self.raw.is_empty() }
    /// The row at an index. `None` when that item is gone from the library, or past the end.
    pub fn get(&self, index: usize) -> Option<&I::Row<'l>> { self.raw.get(index).and_then(Self::row) }
    /// All rows in the order of the ids, with `None` for items that are gone from the library.
    pub fn iter(&self) -> impl ExactSizeIterator<Item = Option<&I::Row<'l>>> { self.raw.iter().map(Self::row) }
    fn row(raw: &<I as crate::own::Id>::Raw) -> Option<&I::Row<'l>> {
        const { assert!(size_of::<I::Row<'static>>() == size_of::<<I as crate::own::Id>::Raw>()) }
        // SAFETY: every I::Row is repr(transparent) over I::Raw. One line of get! names both, and own::Id cannot be implemented elsewhere.
        <I as crate::own::Id>::there(raw).then(|| unsafe { &*std::ptr::from_ref(raw).cast() })
    }
}
impl Library {
    /// The rows of these ids, read in one call.
    pub fn rows<I: Id>(&self, ids: &[I]) -> Rows<'_, I> { let mut rows = Rows::default(); self.fill(ids, &mut rows); rows }
    /// Reads the rows of these ids into `rows`, and reuses its memory.
    pub fn fill<'l, I: Id>(&'l self, ids: &[I], rows: &mut Rows<'l, I>) {
        rows.raw.clear();
        rows.raw.reserve(ids.len());
        // SAFETY: an id is a u32 that is not 0. There is room for ids.len() rows, and the library fills all of them, with zeros for an unknown id.
        unsafe { I::get(self.raw(), ids.as_ptr().cast(), count(ids), rows.raw.as_mut_ptr()); rows.raw.set_len(ids.len()); }
    }
    /// The row of one id, or `None` when the item is gone.
    pub fn row<I: Id>(&self, id: I) -> Option<I::Row<'_>> where for<'l> I::Row<'l>: Copy { self.rows(&[id]).get(0).copied() }
    /// Short rows for items of any kind, with `None` for those that are gone.
    pub fn mixed<'l>(&'l self, items: &[Item]) -> Vec<Option<Row<'l>>> {
        let (kinds, ids): (Vec<u8>, Vec<u32>) = items.iter().map(|i| i.raw()).map(|(kind, id)| (kind as u8, id)).unzip();
        let mut raw = Vec::with_capacity(ids.len());
        // SAFETY: as in fill. kinds and ids have the same length.
        unsafe { sys::sotto_get_rows(self.raw(), kinds.as_ptr(), ids.as_ptr(), count(&ids), raw.as_mut_ptr()); raw.set_len(ids.len()); }
        raw.into_iter().map(|r: sys::sotto_row| (r.kind != sys::SOTTO_NOTHING).then_some(Row(r, PhantomData))).collect()
    }
}
pub(crate) fn count<T>(all: &[T]) -> u32 { u32::try_from(all.len()).expect("more than the library can count") }
