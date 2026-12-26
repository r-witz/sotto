//! Lists, search results, the queue, pictures, colours and lyrics.
//!
//! Lists, results, queues and pictures own memory of the C library. Dropping one frees it, on any thread, and also after the library was closed.
use crate::ids::*;
use crate::{Id, sys, text};
use std::alloc::{Layout, handle_alloc_error};
use std::marker::PhantomData;
use std::ops::Deref;
use std::ptr::NonNull;

/// # Safety
/// `at` points to `count` numbers that do not change during `'l`, or is anything when `count` is 0. `T` is u32, or an id type if no number is 0.
unsafe fn slice<'l, T>(at: *const u32, count: u32) -> &'l [T] {
    const { assert!(size_of::<T>() == size_of::<u32>() && align_of::<T>() == align_of::<u32>()) }
    if count == 0 || at.is_null() { return &[] }
    // SAFETY: the caller guarantees it.
    unsafe { std::slice::from_raw_parts(at.cast(), count as usize) }
}
// The library returns NULL only when it is out of memory.
fn made<T>(at: *mut T) -> NonNull<T> { NonNull::new(at).unwrap_or_else(|| handle_alloc_error(Layout::new::<T>())) }

macro_rules! owned { ($($name:ident $(<$t:ident>)? $free:ident)*) => { $(
    // SAFETY: it owns memory that never changes, and sotto.h allows every function to be called from any thread.
    unsafe impl$(<$t>)? Send for $name$(<$t>)? {}
    // SAFETY: as above.
    unsafe impl$(<$t>)? Sync for $name$(<$t>)? {}
    impl$(<$t>)? Drop for $name$(<$t>)? {
        // SAFETY: the library made it, and it is freed only here.
        fn drop(&mut self) { unsafe { sys::$free(self.raw.as_ptr()) } }
    }
)* } }
owned!(List<I> sotto_free_list Mixed sotto_free_list Results sotto_free_results Queue sotto_free_queue);

/// The beginning of a letter or a year in a list. See [`Sotto::marks`](crate::Sotto::marks).
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct Mark {
    /// The first item of the list that it stands for.
    pub index: usize,
    /// Sorted by name or artist: the first letter as a capital, as a Unicode character, with '#' for digits and signs. By year or date added: the year. By
    /// count: the number of albums. 0: none of these, such as an unknown year or a Chinese name.
    pub value: u32,
}

/// Ids of one kind, as a slice. A list never changes: request a new one when an event says that lists have changed.
pub struct List<I> { raw: NonNull<sys::sotto_list>, of: PhantomData<I> }
impl<I: Id> List<I> {
    /// # Safety
    /// `raw` comes from a function that returns a list of this kind, and may be NULL when memory ran out. The new value owns it.
    pub(crate) unsafe fn new(raw: *mut sys::sotto_list) -> Self { List { raw: made(raw), of: PhantomData } }
}
impl<I> Deref for List<I> {
    type Target = [I];
    fn deref(&self) -> &[I] {
        // SAFETY: the library wrote count ids of this kind, and ids in a list are never 0.
        unsafe { let list = self.raw.as_ref(); slice(list.ids, list.count) }
    }
}

/// A list whose items can be of different kinds.
pub struct Mixed { raw: NonNull<sys::sotto_list> }
impl Mixed {
    /// # Safety
    /// As for [`List::new`].
    pub(crate) unsafe fn new(raw: *mut sys::sotto_list) -> Self { Mixed { raw: made(raw) } }
    fn list(&self) -> &sys::sotto_list {
        // SAFETY: the library made it, and never changes it.
        unsafe { self.raw.as_ref() }
    }
    /// The number of items.
    pub fn len(&self) -> usize { self.list().count as usize }
    /// Whether the list is empty.
    pub fn is_empty(&self) -> bool { self.len() == 0 }
    /// The item at an index, or `None` past the end.
    pub fn get(&self, index: usize) -> Option<Item> {
        let list = self.list();
        if index >= self.len() { return None }
        // SAFETY: both arrays have count entries. kinds is NULL when all items are of one kind.
        unsafe { Item::from_raw(if list.kinds.is_null() { list.kind } else { (*list.kinds.add(index)).into() }, *list.ids.add(index)) }
    }
    /// All items, in order.
    pub fn iter(&self) -> impl Iterator<Item = Item> { (0..self.len()).filter_map(|i| self.get(i)) }
}

/// What a search found, the best matches first.
pub struct Results { raw: NonNull<sys::sotto_results> }
#[allow(clippy::undocumented_unsafe_blocks)] // as in List
impl Results {
    /// # Safety
    /// As for [`List::new`].
    pub(crate) unsafe fn new(raw: *mut sys::sotto_results) -> Self { Results { raw: made(raw) } }
    fn all(&self) -> &sys::sotto_results { unsafe { self.raw.as_ref() } }
    /// The best match of all, or `None` when nothing stands out.
    pub fn best(&self) -> Option<Item> { Item::from_raw(self.all().best_kind, self.all().best) }
    /// Tracks.
    pub fn tracks(&self) -> &[TrackId] { let l = &self.all().tracks; unsafe { slice(l.ids, l.count) } }
    /// Albums.
    pub fn albums(&self) -> &[AlbumId] { let l = &self.all().albums; unsafe { slice(l.ids, l.count) } }
    /// Artists.
    pub fn artists(&self) -> &[ArtistId] { let l = &self.all().artists; unsafe { slice(l.ids, l.count) } }
    /// Playlists.
    pub fn playlists(&self) -> &[PlaylistId] { let l = &self.all().playlists; unsafe { slice(l.ids, l.count) } }
    /// Tracks that match only in their lyrics.
    pub fn lyrics(&self) -> &[TrackId] { let l = &self.all().lyrics; unsafe { slice(l.ids, l.count) } }
    /// The number of the matching line, for each track of [`lyrics`](Results::lyrics).
    pub fn lines(&self) -> &[u32] { unsafe { slice(self.all().lines, self.all().lyrics.count) } }
    /// The matching line itself, for each track of [`lyrics`](Results::lyrics), and when it begins, in ms. `None` when the time is not known.
    pub fn found_lines(&self) -> impl ExactSizeIterator<Item = (&str, Option<u32>)> {
        let all = self.all();
        (0..all.lyrics.count as usize).map(move |i| unsafe { (text(*all.texts.add(i)), Some(*all.times.add(i)).filter(|&t| t != u32::MAX)) })
    }
    /// For each of [`playlists`](Results::playlists), how many of [`tracks`](Results::tracks) it holds. 0: it was found by its title.
    pub fn matches(&self) -> &[u32] { unsafe { slice(self.all().matches, self.all().playlists.count) } }
}

/// The queue in playing order, with past tracks first.
pub struct Queue { raw: NonNull<sys::sotto_queue> }
#[allow(clippy::undocumented_unsafe_blocks)] // as in List
impl Queue {
    /// # Safety
    /// As for [`List::new`].
    pub(crate) unsafe fn new(raw: *mut sys::sotto_queue) -> Self { Queue { raw: made(raw) } }
    fn all(&self) -> &sys::sotto_queue { unsafe { self.raw.as_ref() } }
    /// The tracks.
    pub fn tracks(&self) -> &[TrackId] { unsafe { slice(self.all().tracks, self.all().count) } }
    /// The entry of each track. An entry keeps its number when others move.
    pub fn entries(&self) -> &[EntryId] { unsafe { slice(self.all().entries, self.all().count) } }
    /// The index of the current track.
    pub fn current(&self) -> Option<usize> { Some(self.all().current as usize).filter(|&i| i < self.tracks().len()) }
}

/// A cover, ready to be drawn.
pub struct Picture { raw: sys::sotto_picture }
// SAFETY: the pixels never change, and sotto.h allows every function to be called from any thread.
unsafe impl Send for Picture {}
// SAFETY: as above.
unsafe impl Sync for Picture {}
impl Picture {
    pub(crate) fn new(raw: sys::sotto_picture) -> Self { Picture { raw } }
    /// In physical pixels.
    pub fn width(&self) -> u32 { self.raw.width }
    /// In physical pixels.
    pub fn height(&self) -> u32 { self.raw.height }
    /// The pixels: width * height * 4 bytes, in the order red, green, blue, 255.
    pub fn rgba(&self) -> &[u8] {
        if self.raw.rgba.is_null() { return &[] }
        // SAFETY: the library made it with this size, and keeps it until sotto_free_picture.
        unsafe { std::slice::from_raw_parts(self.raw.rgba, self.raw.width as usize * self.raw.height as usize * 4) }
    }
}
impl Drop for Picture {
    fn drop(&mut self) {
        // SAFETY: the library made it, and it is freed only here.
        unsafe { sys::sotto_free_picture(&mut self.raw) }
    }
}

/// The colours of a page as 0xRRGGBB, and the picture behind it.
#[repr(transparent)]
pub struct Look(sys::sotto_look);
impl Look {
    /// For the background of a button.
    pub fn fill(&self) -> u32 { self.0.fill }
    /// For lines.
    pub fn line(&self) -> u32 { self.0.line }
    /// For text.
    pub fn text(&self) -> u32 { self.0.text }
    /// For text and icons on a button.
    pub fn on_fill(&self) -> u32 { self.0.on_fill }
    /// The opacity at which to draw the backdrop.
    pub fn opacity(&self) -> f32 { self.0.opacity }
    /// The picture behind the page: 96 by 96 pixels, RGBA, to be drawn enlarged to the size of the page.
    pub fn backdrop(&self) -> &[u8] { &self.0.backdrop }
}

/// The lyrics of a track.
#[derive(Clone, Copy)]
pub struct Lyrics<'l> { raw: sys::sotto_lyrics, of: PhantomData<&'l str> }
// SAFETY: the texts do not change during 'l.
unsafe impl Send for Lyrics<'_> {}
// SAFETY: as above.
unsafe impl Sync for Lyrics<'_> {}
impl<'l> Lyrics<'l> {
    pub(crate) fn new(raw: sys::sotto_lyrics) -> Self { Lyrics { raw, of: PhantomData } }
    /// The time in milliseconds at which each line begins, in rising order. `None` when the times are unknown.
    pub fn times(&self) -> Option<&'l [u32]> {
        // SAFETY: there is one time for each line, and they do not change during 'l.
        (self.raw.timed != 0).then(|| unsafe { slice(self.raw.times, self.raw.count) })
    }
    /// The lines.
    pub fn lines(&self) -> impl ExactSizeIterator<Item = &'l str> + use<'l> {
        let raw = self.raw;
        // SAFETY: there are count texts, and they do not change during 'l.
        (0..raw.count as usize).map(move |i| unsafe { text(*raw.lines.add(i)) })
    }
}
