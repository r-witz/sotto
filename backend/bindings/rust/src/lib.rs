//! Safe Rust bindings for Sotto, the library behind a music app: music library, search, player, servers and pictures. Everything but drawing.
//!
//! ```no_run
//! use sotto::{Config, Event, Filter, Item, Library, Sort, TrackId};
//!
//! let mut library = Library::open(Config { data_folder: "/tmp/sotto".into(), ..Config::default() })?;
//! library.use_files()?;
//! library.add_folder("/home/me/Music")?;
//! while let Some(event) = library.wait(std::time::Duration::from_secs(60)) {
//!     if event != Event::Library { continue }
//!     let tracks = library.list::<TrackId>(Item::Everything, Sort::NAME, Filter::NONE, "");
//!     for track in library.rows(&tracks).iter().flatten() { println!("{} by {}", track.title(), track.artist_name()) }
//!     library.play_tracks(&tracks, Some(0), false, None)?;
//! }
//! # Ok::<(), sotto::Problem>(())
//! ```
//!
//! # Sotto and Library
//!
//! - [`Sotto`] has every function that returns no text. It is cheap to clone and can be used from any thread. No call waits for the disk or the network.
//! - [`Library`] exists once, for the part of the app that draws. It also returns texts and reads events, and dereferences to `Sotto`.
//!
//! The C library keeps every text at the same address until the event [`Event::Source`] is read, and may free all of them then. So a text borrows
//! the `Library`, and reading an event borrows it mutably. Holding a text for too long is therefore a compile error, and no text has to be copied
//! or counted:
//!
//! ```compile_fail,E0502
//! # fn f(mut library: sotto::Library, id: sotto::TrackId) {
//! let track = library.row(id).unwrap();
//! library.next_event(); // may free the title
//! println!("{}", track.title());
//! # }
//! ```
//!
//! `sotto.h` describes every function in full. The names are nearly the same: [`list`](Sotto::list) calls `sotto_get_list`.
mod events;
mod ids;
mod made;
mod player;
mod rows;
#[rustfmt::skip]
pub mod sys;

pub use events::*;
pub use ids::*;
pub use made::*;
pub use player::*;
pub use rows::*;

use rows::count;
use std::cell::Cell;
use std::ffi::{CStr, CString, c_char, c_void};
use std::mem::ManuallyDrop;
use std::ops::{Deref, Range};
use std::panic::{AssertUnwindSafe, catch_unwind};
use std::path::{Path, PathBuf};
use std::ptr::{NonNull, null, null_mut};
use std::sync::Arc;

mod own { // private, so that no other crate can implement Id
    pub trait Id {
        const KIND: u32;
        type Raw: Copy;
        /// # Safety
        /// `ids` points to `count` ids, and `out` has room for as many rows.
        unsafe fn get(s: *mut crate::sys::sotto, ids: *const u32, count: u32, out: *mut Self::Raw);
        fn there(raw: &Self::Raw) -> bool;
    }
}

/// How to open the library.
#[derive(Default)]
pub struct Config {
    /// Holds what must not be lost: likes, playlists, history and the library itself. Only one program can have it open.
    pub data_folder: PathBuf,
    /// Holds what may be deleted at any time: pictures and streamed music. `None` puts it inside `data_folder`.
    pub cache_folder: Option<PathBuf>,
    /// The name that servers show for this device.
    pub device_name: String,
    /// The number of threads for scans and pictures. 0 chooses it by the processor.
    pub threads: u32,
    /// Opens no sound card, but time passes as if music played. For tests.
    pub silent: bool,
    /// Limits the size of `cache_folder`. 0 stands for 1 GB.
    pub cache_bytes: u64,
    /// Limits the memory for pictures that were made and may be asked for again. 0 stands for 64 MB. An app that keeps the covers it draws needs 8 MB.
    pub picture_memory: u64,
    /// Where the tokens of servers are stored. `None` stores them in a file that only its owner can read.
    pub secrets: Option<Box<dyn Secrets>>,
}
/// A safe place for tokens, for example the keychain of the system. The library calls it from its own threads.
pub trait Secrets: Send + Sync {
    /// The value stored under this key.
    fn get(&self, key: &str) -> Option<String>;
    /// Stores a value. `None` deletes it.
    fn set(&self, key: &str, value: Option<&str>);
}

struct Host { bell: Bell, secrets: Option<Box<dyn Secrets>> }
struct Open { raw: NonNull<sys::sotto>, host: Arc<Host> } // not a Box, because moving a Box asserts that nobody else points into it, and C does
// SAFETY: "Every function may be called from any thread" (sotto.h); a Host is Send and Sync.
unsafe impl Send for Open {}
// SAFETY: as above.
unsafe impl Sync for Open {}
struct Closing(NonNull<sys::sotto>);
// SAFETY: as for Open.
unsafe impl Send for Closing {}
impl Closing {
    fn close(self) {
        // SAFETY: the last Sotto is gone, so no other call is running and none can follow. The caller keeps the host alive until this returns.
        unsafe { sys::sotto_close(self.0.as_ptr()) }
    }
}
impl Drop for Open {
    fn drop(&mut self) {
        let closing = Closing(self.raw);
        if !CALLED.get() { return closing.close() }
        // This drop happens inside a call from the library, for example when its wake-up drops the last task that held it. sotto_close would wait for
        // this very thread, so another thread has to close.
        let host = ManuallyDrop::new(self.host.clone()); // if no thread can be started, the library stays open and still needs its host
        let _ = std::thread::Builder::new().name("sotto closes".into()).spawn(move || { closing.close(); drop(ManuallyDrop::into_inner(host)) });
    }
}

/// A handle for any thread, with everything but texts and events. It is cheap to clone.
///
/// The library is saved and closed when the last `Sotto` and the [`Library`] have been dropped. That is finished when the last drop returns, or shortly
/// after when the drop happens inside a [`Waker`](std::task::Waker) or [`Secrets`] that the library is calling.
#[derive(Clone)]
pub struct Sotto(Arc<Open>);

/// The handle that returns texts and reads events. There is one for each open library.
pub struct Library(Sotto);
impl Deref for Library { type Target = Sotto; fn deref(&self) -> &Sotto { &self.0 } }

thread_local! { static CALLED: Cell<bool> = const { Cell::new(false) } } // true while the library is calling us on this thread
// Runs a callback. A panic must not unwind through C, so it is reported as usual and C gets `instead`.
fn guard<T>(instead: T, f: impl FnOnce() -> T) -> T {
    let before = CALLED.replace(true); // calls can be nested: one library may be closed inside a callback of another
    let result = catch_unwind(AssertUnwindSafe(f)).unwrap_or_else(|panic| {
        if let Err(again) = catch_unwind(AssertUnwindSafe(|| drop(panic))) { std::mem::forget(again) } // dropping the payload of a panic can panic too
        instead
    });
    CALLED.set(before);
    result
}
unsafe extern "C" fn wake(user: *mut c_void) {
    // SAFETY: user is the Host from Library::open, which lives until sotto_close has returned.
    guard((), || unsafe { &*user.cast::<Host>() }.bell.ring())
}
unsafe extern "C" fn secret_get(user: *mut c_void, key: *const c_char, value: *mut c_char, size: usize) -> i32 {
    guard(-1, || {
        // SAFETY: as in wake. The key is a valid string during this call.
        let found = unsafe { (*user.cast::<Host>()).secrets.as_ref().and_then(|s| s.get(text(key))) };
        let Some(found) = found else { return -1 };
        // SAFETY: there is room for size bytes.
        unsafe { found.as_ptr().copy_to_nonoverlapping(value.cast(), found.len().min(size)) }
        i32::try_from(found.len()).unwrap_or(-1)
    })
}
unsafe extern "C" fn secret_set(user: *mut c_void, key: *const c_char, value: *const c_char) {
    // SAFETY: as in secret_get.
    guard((), || unsafe { if let Some(s) = &(*user.cast::<Host>()).secrets { s.set(text(key), (!value.is_null()).then(|| text(value))) } })
}

/// # Safety
/// `at` is NULL, or a string that does not change during `'l`.
pub(crate) unsafe fn text<'l>(at: *const c_char) -> &'l str {
    if at.is_null() { return "" }
    // SAFETY: the caller guarantees it.
    let bytes = unsafe { CStr::from_ptr(at) }.to_bytes();
    // sotto.h promises UTF-8, but this does not rely on it.
    std::str::from_utf8(bytes).unwrap_or_else(|e| std::str::from_utf8(&bytes[..e.valid_up_to()]).unwrap_or(""))
}
/// # Safety
/// As for [`text`].
unsafe fn path<'l>(at: *const c_char) -> &'l Path {
    #[cfg(unix)]
    // SAFETY: the caller guarantees it. The bytes come from the file system and need not be UTF-8.
    return Path::new(<std::ffi::OsStr as std::os::unix::ffi::OsStrExt>::from_bytes(if at.is_null() { b"" } else { unsafe { CStr::from_ptr(at) }.to_bytes() }));
    #[cfg(not(unix))]
    // SAFETY: the caller guarantees it.
    return Path::new(unsafe { text(at) });
}
fn given(text: impl Into<Vec<u8>>) -> CString { // zero bytes are left out, because a C string ends at the first one
    CString::new(text).unwrap_or_else(|e| { let mut bytes = e.into_vec(); bytes.retain(|&b| b != 0); CString::new(bytes).unwrap_or_default() })
}
fn given_path(path: &Path) -> CString { given(path.as_os_str().as_encoded_bytes()) }

// SAFETY of the calls that fill a struct: see the comment at `impl Sotto` below.
#[allow(clippy::undocumented_unsafe_blocks)]
impl Library {
    /// Opens the library in `data_folder`, or creates a new one. Fails with [`Problem::IN_USE`] when another program has the folder open. Damaged data is
    /// not an error: everything that can still be read is kept.
    ///
    /// # Panics
    /// When the C library was built from another `sotto.h` than this crate: their structs would not match.
    pub fn open(config: Config) -> Result<Library, Problem> {
        assert_eq!(unsafe { sys::sotto_layout() }, sys::SOTTO_LAYOUT, "libsotto was built from another sotto.h than this crate. Build both again.");
        let host = Arc::new(Host { bell: Bell::default(), secrets: config.secrets });
        let secrets = host.secrets.is_some();
        let calls = sys::sotto_host {
            user: Arc::as_ptr(&host).cast_mut().cast(), wake: Some(wake), http: None, http_cancel: None, http_now: None, files: null(),
            secret_get: secrets.then_some(secret_get as _), secret_set: secrets.then_some(secret_set as _),
        };
        let (data, cache, device) = (given_path(&config.data_folder), config.cache_folder.as_deref().map(given_path), given(config.device_name));
        let c = sys::sotto_config {
            layout: sys::SOTTO_LAYOUT, data_folder: data.as_ptr(), cache_folder: cache.as_ref().map_or(null(), |c| c.as_ptr()), device_name: device.as_ptr(),
            host: &calls, manual: 0, threads: i32::try_from(config.threads).unwrap_or(i32::MAX), silent: config.silent.into(), cache_bytes: config.cache_bytes,
            picture_memory: config.picture_memory,
        };
        let mut raw = null_mut();
        // SAFETY: everything that c points to lives until this returns, and the host behind `user` until sotto_close: see Open.
        check(unsafe { sys::sotto_open(&c, &mut raw) })?;
        Ok(Library(Sotto(Arc::new(Open { raw: NonNull::new(raw).ok_or(Problem::NO_MEMORY)?, host }))))
    }
    /// A handle for other threads.
    pub fn sotto(&self) -> Sotto { self.0.clone() }

    /// Where the music comes from now.
    pub fn source(&self) -> SourceState<'_> { SourceState::new(self.filled(|s, out| unsafe { sys::sotto_get_source(s, out) })) }
    /// What is known of a source that is not in use, or `None` when [`sign_in`](Sotto::sign_in) is needed first.
    pub fn known(&self, source: Source) -> Option<SourceState<'_>> {
        let mut known = 0;
        let raw = self.filled(|s, out| known = unsafe { sys::sotto_get_known(s, source.0, out) });
        (known != 0).then(|| SourceState::new(raw))
    }
    /// The folders of local files.
    pub fn folders(&self) -> Vec<&Path> {
        // SAFETY: an index that is too large gives "".
        (0..unsafe { sys::sotto_folder_count(self.raw()) }).map(|i| unsafe { path(sys::sotto_folder(self.raw(), i)) }).filter(|p| !p.as_os_str().is_empty()).collect()
    }
    /// How far signing in has come.
    pub fn sign_in_state(&self) -> SignIn<'_> {
        let s: sys::sotto_sign_in_state = self.filled(|s, out| unsafe { sys::sotto_get_sign_in(s, out) });
        // SAFETY: the texts belong to the library and live as long as this borrow.
        unsafe { SignIn { source: Source(s.r#type), running: s.running != 0, problem: check(s.problem).err(), code: text(s.code), link: text(s.link) } }
    }
    /// The path of the file, or `None` for a track on a server and an unknown id.
    pub fn track_path(&self, track: TrackId) -> Option<&Path> {
        // SAFETY: the text belongs to the library and lives as long as this borrow.
        Some(unsafe { path(sys::sotto_track_path(self.raw(), track.get())) }).filter(|p| !p.as_os_str().is_empty())
    }
    /// A small value that the app has stored under `key`, for example "theme", or "" when there is none.
    pub fn note(&self, key: &str) -> &str {
        // SAFETY: the text belongs to the library and lives as long as this borrow.
        unsafe { text(sys::sotto_get_note(self.raw(), given(key).as_ptr())) }
    }
    /// The outputs of this device. The first entry stands for the one that the system chooses.
    pub fn outputs(&self) -> Vec<Output<'_>> {
        // SAFETY: no pointer is passed.
        (0..unsafe { sys::sotto_output_count(self.raw()) }).filter_map(|i| self.output_at(i)).collect()
    }
    /// The output in use.
    pub fn output(&self) -> Option<Output<'_>> { self.output_at(sys::SOTTO_ANY) }
    fn output_at(&self, index: u32) -> Option<Output<'_>> {
        let mut answer = 0;
        let raw = self.filled(|s, out| answer = unsafe { sys::sotto_get_output(s, index, out) });
        (answer >= 0).then(|| Output::new(raw))
    }
    /// The lyrics of a track. `Pending` means that they are being fetched and [`Event::Lyrics`] will follow. [`Problem::NOT_FOUND`] means that there are none.
    pub fn lyrics(&self, track: TrackId) -> Answer<Lyrics<'_>> {
        let mut answer = 0;
        let raw = self.filled(|s, out| answer = unsafe { sys::sotto_get_lyrics(s, track.get(), out) });
        answered(answer, || Lyrics::new(raw))
    }
    /// The path of the cover as an image file, for a lock screen. Works like [`cover`](Sotto::cover).
    pub fn cover_file(&self, cover: CoverId, side: u32) -> Answer<&Path> {
        let mut at = null();
        // SAFETY: the text belongs to the library and lives as long as this borrow.
        answered(unsafe { sys::sotto_cover_file(self.raw(), cover.get(), side, &mut at) }, || unsafe { path(at) })
    }
}

/// The answer for something that may not be ready. After `Pending`, an event follows: ask again then.
pub type Answer<T> = std::task::Poll<Result<T, Problem>>;
fn answered<T>(answer: i32, value: impl FnOnce() -> T) -> Answer<T> {
    match answer { sys::SOTTO_WAIT => Answer::Pending, 1.. => Answer::Ready(Ok(value())), problem => Answer::Ready(Err(Problem(problem))) }
}
fn change(number: u32) -> Option<Change> { Change::new(number) }

// SAFETY of all calls below: the library stays open as long as self exists, any number is a valid argument, and every pointer is valid until the call
// returns and points to as much memory as sotto.h asks for.
#[allow(clippy::undocumented_unsafe_blocks)]
impl Sotto {
    pub(crate) fn raw(&self) -> *mut sys::sotto { self.0.raw.as_ptr() }
    /// The raw handle, for functions of [`sys`] that this crate does not wrap. It is valid until the last `Sotto` is dropped. Do not close it, and do not
    /// read events from it.
    pub fn as_raw(&self) -> *mut sys::sotto { self.raw() }
    pub(crate) fn bell(&self) -> &Bell { &self.0.host.bell }
    /// Returns a struct that `fill` lets the library write. [`Plain`] guarantees that all zeros are valid before that.
    pub(crate) fn filled<T: Copy + Plain>(&self, fill: impl FnOnce(*mut sys::sotto, *mut T)) -> T {
        let mut out = unsafe { std::mem::zeroed() };
        fill(self.raw(), &mut out);
        out
    }

    /// Saves now, and frees memory that can be filled again. Call it when the app goes to the background.
    pub fn rest(&self) { unsafe { sys::sotto_rest(self.raw()) } }
    /// Allows measuring the loudness of tracks that do not state it. Allow it while the device charges or is idle.
    pub fn measure(&self, allowed: bool) { unsafe { sys::sotto_measure(self.raw(), allowed.into()) } }

    /// Switches to local files. [`Event::Source`] follows when they are ready.
    pub fn use_files(&self) -> Result<(), Problem> { check(unsafe { sys::sotto_use_files(self.raw()) }) }
    /// Switches to a server that the user has signed in to.
    pub fn use_server(&self, server: Source) -> Result<(), Problem> { check(unsafe { sys::sotto_use_server(self.raw(), server.0) }) }
    /// Adds a folder with music, and scans it. While a server is in use, the scan waits until [`use_files`](Self::use_files).
    pub fn add_folder(&self, folder: impl AsRef<Path>) -> Result<(), Problem> { check(unsafe { sys::sotto_add_folder(self.raw(), given_path(folder.as_ref()).as_ptr()) }) }
    /// Removes a folder. This starts a scan, and the tracks disappear when it has ended.
    pub fn remove_folder(&self, folder: impl AsRef<Path>) -> Result<(), Problem> { check(unsafe { sys::sotto_remove_folder(self.raw(), given_path(folder.as_ref()).as_ptr()) }) }
    /// Looks for new, changed and removed music. `thorough` reads every file again, even when its size and date are the same.
    pub fn scan(&self, thorough: bool) -> Result<(), Problem> { check(unsafe { sys::sotto_scan(self.raw(), thorough.into()) }) }
    /// The progress of the scan, or the result of the last one.
    pub fn scan_state(&self) -> Scan { Scan::new(self.filled(|s, out| unsafe { sys::sotto_get_scan(s, out) })) }
    /// Signs in, and switches to the server when that works. [`Event::SignIn`] reports the progress. The password is not stored.
    pub fn sign_in(&self, server: Source, address: &str, user: &str, password: &str) -> Result<(), Problem> {
        check(unsafe { sys::sotto_sign_in(self.raw(), server.0, given(address).as_ptr(), given(user).as_ptr(), given(password).as_ptr()) })
    }
    /// Stops signing in.
    pub fn cancel_sign_in(&self) { unsafe { sys::sotto_cancel_sign_in(self.raw()) } }
    /// Forgets the token, and deletes everything stored here about servers of that type, including downloads. Nothing is deleted on the server. Ask the
    /// user first.
    pub fn sign_out(&self, server: Source) { unsafe { sys::sotto_sign_out(self.raw(), server.0) } }

    /// The tracks, albums or other items that belong to `of`. With `find`, only those that contain all of its words. An unknown id gives an empty list.
    pub fn list<I: Id>(&self, of: impl Into<Item>, sort: Sort, filter: Filter, find: &str) -> List<I> {
        let (kind, id) = of.into().raw();
        unsafe { List::new(sys::sotto_get_list(self.raw(), I::KIND, kind, id, sort.0, filter.0, given(find).as_ptr())) }
    }
    /// The most played tracks of an artist. When none was played, liked tracks come first.
    pub fn most_played(&self, artist: ArtistId, limit: u32) -> List<TrackId> { unsafe { List::new(sys::sotto_most_played(self.raw(), artist.get(), limit)) } }
    /// Albums similar to an album, or artists similar to an artist.
    pub fn similar<I: Alike>(&self, to: I, limit: u32) -> List<I> { unsafe { List::new(sys::sotto_similar(self.raw(), I::KIND, to.into().raw().1, limit)) } }
    /// How long these tracks are together, in milliseconds.
    pub fn length_of(&self, tracks: &[TrackId]) -> u64 { unsafe { sys::sotto_length_of(self.raw(), tracks.as_ptr().cast(), rows::count(tracks)) } }
    /// Where each letter or year begins in a list that was requested with this `sort`, for a fast scroll bar. [`Sort::OWN`] has no marks.
    pub fn marks<I: Id>(&self, list: &[I], sort: Sort) -> Vec<Mark> {
        const MOST: usize = 512;
        let mut marks: Vec<sys::sotto_mark> = Vec::with_capacity(MOST);
        // An id is a u32 that is not 0. The library fills as many marks as it returns.
        unsafe { let n = sys::sotto_get_marks(self.raw(), I::KIND, list.as_ptr().cast(), rows::count(list), sort.0, marks.as_mut_ptr(), MOST as u32); marks.set_len(n as usize); }
        marks.into_iter().map(|m| Mark { index: m.index as usize, value: m.value }).collect()
    }
    /// Searches everything, and returns at most `limit` results of each kind. 0 stands for 50.
    pub fn search(&self, words: &str, limit: u32) -> Results { unsafe { Results::new(sys::sotto_search(self.raw(), given(words).as_ptr(), limit)) } }
    /// Adds something that was opened from the results to [`recent_searches`](Self::recent_searches).
    pub fn remember_search(&self, item: impl Into<Item>) { let (kind, id) = item.into().raw(); unsafe { sys::sotto_remember_search(self.raw(), kind, id) } }
    /// What was opened from search results, the latest first.
    pub fn recent_searches(&self) -> Mixed { unsafe { Mixed::new(sys::sotto_recent_searches(self.raw())) } }
    /// Removes something from [`recent_searches`](Self::recent_searches). `None` removes all.
    pub fn forget_search(&self, item: Option<Item>) -> Option<Change> { let (kind, id) = Item::raw_of(item); change(unsafe { sys::sotto_forget_search(self.raw(), kind, id) }) }

    /// Takes back a change.
    pub fn undo(&self, change: Change) -> Result<(), Problem> { check(unsafe { sys::sotto_undo(self.raw(), change.get()) }) }
    /// Likes something, or removes the like. Returns `None` when nothing changed.
    pub fn like(&self, item: impl Into<Item>, liked: bool) -> Option<Change> { let (kind, id) = item.into().raw(); change(unsafe { sys::sotto_like(self.raw(), kind, id, liked.into()) }) }
    /// Creates an empty playlist. Returns `None` when that is not possible, for example while no source is in use.
    pub fn new_playlist(&self, title: &str) -> Option<PlaylistId> { PlaylistId::new(unsafe { sys::sotto_new_playlist(self.raw(), given(title).as_ptr()) }) }
    /// Renames a playlist.
    pub fn rename_playlist(&self, playlist: PlaylistId, title: &str) -> Option<Change> { change(unsafe { sys::sotto_rename_playlist(self.raw(), playlist.get(), given(title).as_ptr()) }) }
    /// Deletes a playlist. Its tracks stay in the library.
    pub fn delete_playlist(&self, playlist: PlaylistId) -> Option<Change> { change(unsafe { sys::sotto_delete_playlist(self.raw(), playlist.get()) }) }
    /// Adds a track, or all tracks of an album, artist or playlist, at the end.
    pub fn playlist_add(&self, playlist: PlaylistId, item: impl Into<Item>) -> Option<Change> { let (kind, id) = item.into().raw(); change(unsafe { sys::sotto_playlist_add(self.raw(), playlist.get(), kind, id) }) }
    /// Removes the tracks at these indices.
    pub fn playlist_remove(&self, playlist: PlaylistId, places: Range<u32>) -> Option<Change> { change(unsafe { sys::sotto_playlist_remove(self.raw(), playlist.get(), places.start, places.end.saturating_sub(places.start)) }) }
    /// Moves one track to another index.
    pub fn playlist_move(&self, playlist: PlaylistId, from: u32, to: u32) -> Option<Change> { change(unsafe { sys::sotto_playlist_move(self.raw(), playlist.get(), from, to) }) }
    /// What is pinned to the home page.
    pub fn pins(&self) -> Mixed { unsafe { Mixed::new(sys::sotto_pins(self.raw())) } }
    /// Pins or unpins something. Also returns `None` when there are already nine pins.
    pub fn pin(&self, item: impl Into<Item>, pinned: bool) -> Option<Change> { let (kind, id) = item.into().raw(); change(unsafe { sys::sotto_pin(self.raw(), kind, id, pinned.into()) }) }
    /// Moves a pin to another index.
    pub fn move_pin(&self, from: u32, to: u32) -> Option<Change> { change(unsafe { sys::sotto_move_pin(self.raw(), from, to) }) }
    /// The albums, playlists and artists that were played, the latest first.
    pub fn recent(&self, limit: u32) -> Mixed { unsafe { Mixed::new(sys::sotto_recent(self.raw(), limit)) } }
    /// The content of a section of the home page. Do not show an empty section.
    pub fn home(&self, section: Section, limit: u32) -> Mixed { unsafe { Mixed::new(sys::sotto_home(self.raw(), section.0, limit)) } }
    /// The order of the first four sections, and whether each is shown.
    pub fn home_order(&self) -> [(Section, bool); 4] {
        let (mut sections, mut shown) = ([0; 4], [0; 4]);
        unsafe { sys::sotto_get_home_order(self.raw(), sections.as_mut_ptr(), shown.as_mut_ptr()) }
        std::array::from_fn(|i| (Section(sections[i].into()), shown[i] != 0))
    }
    /// Changes the order of the first four sections, and which of them are shown.
    pub fn set_home_order(&self, order: [(Section, bool); 4]) { unsafe { sys::sotto_set_home_order(self.raw(), order.map(|o| o.0.0 as u8).as_ptr(), order.map(|o| o.1.into()).as_ptr()) } }
    /// Downloads something to this device, or removes the download.
    pub fn download(&self, item: impl Into<Item>, keep: bool) -> Option<Change> { let (kind, id) = item.into().raw(); change(unsafe { sys::sotto_download(self.raw(), kind, id, keep.into()) }) }
    /// The progress of a download. [`Item::Everything`] gives all that are running.
    pub fn download_state(&self, item: impl Into<Item>) -> Download { let (kind, id) = item.into().raw(); Download::new(self.filled(|s, out| unsafe { sys::sotto_get_download(s, kind, id, out) })) }
    /// Stores a small value for the app. [`Library::note`] reads it.
    pub fn set_note(&self, key: &str, value: &str) { unsafe { sys::sotto_set_note(self.raw(), given(key).as_ptr(), given(value).as_ptr()) } }

    /// Replaces the queue with all tracks of `item` and plays from index `start`. `None` starts with any track. With `shuffle` that track comes first and the
    /// others follow in random order.
    pub fn play(&self, item: impl Into<Item>, start: Option<u32>, shuffle: bool) -> Result<(), Problem> {
        let (kind, id) = item.into().raw();
        check(unsafe { sys::sotto_play(self.raw(), kind, id, start.unwrap_or(sys::SOTTO_ANY), shuffle.into()) })
    }
    /// Plays tracks in the order of a page. `from` is the page they were on, which then appears in [`recent`](Self::recent).
    pub fn play_tracks(&self, tracks: &[TrackId], start: Option<u32>, shuffle: bool, from: Option<Item>) -> Result<(), Problem> {
        let (kind, id) = Item::raw_of(from);
        check(unsafe { sys::sotto_play_tracks(self.raw(), tracks.as_ptr().cast(), count(tracks), start.unwrap_or(sys::SOTTO_ANY), shuffle.into(), kind, id) })
    }
    /// Adds something to the queue after the current track.
    pub fn play_next(&self, item: impl Into<Item>) -> Option<Change> { let (kind, id) = item.into().raw(); change(unsafe { sys::sotto_play_next(self.raw(), kind, id) }) }
    /// Adds something at the end of the queue.
    pub fn play_last(&self, item: impl Into<Item>) -> Option<Change> { let (kind, id) = item.into().raw(); change(unsafe { sys::sotto_play_last(self.raw(), kind, id) }) }
    /// Plays or pauses.
    pub fn set_playing(&self, playing: bool) { unsafe { sys::sotto_set_playing(self.raw(), playing.into()) } }
    /// Goes to the next track.
    pub fn next(&self) { unsafe { sys::sotto_next(self.raw()) } }
    /// Goes back to the previous track, or to the start of this one when more than 4 seconds of it were heard.
    pub fn previous(&self) { unsafe { sys::sotto_previous(self.raw()) } }
    /// Jumps to a position in milliseconds.
    pub fn seek(&self, position: u32) { unsafe { sys::sotto_seek(self.raw(), position) } }
    /// Sets what happens after the last track.
    pub fn set_repeat(&self, repeat: Repeat) { unsafe { sys::sotto_set_repeat(self.raw(), repeat.0) } }
    /// Shuffles what comes next. Turning it off restores the original order.
    pub fn set_shuffle(&self, shuffle: bool) { unsafe { sys::sotto_set_shuffle(self.raw(), shuffle.into()) } }
    /// What plays, and how.
    pub fn player(&self) -> Player { Player::new(self.filled(|s, out| unsafe { sys::sotto_get_player(s, out) })) }
    /// The whole queue, past tracks included. Right after more than 512 tracks were shuffled, it may be incomplete and end 64 or more tracks after the
    /// current one. [`Event::Queue`] follows once it is complete.
    pub fn queue(&self) -> Queue { unsafe { Queue::new(sys::sotto_get_queue(self.raw())) } }
    /// Jumps to an entry.
    pub fn queue_go(&self, entry: EntryId) { unsafe { sys::sotto_queue_go(self.raw(), entry.get()) } }
    /// Removes an entry.
    pub fn queue_remove(&self, entry: EntryId) -> Option<Change> { change(unsafe { sys::sotto_queue_remove(self.raw(), entry.get()) }) }
    /// Moves an entry in front of the entry `before`. `None` moves it to the end.
    pub fn queue_move(&self, entry: EntryId, before: Option<EntryId>) -> Option<Change> { change(unsafe { sys::sotto_queue_move(self.raw(), entry.get(), before.map_or(0, EntryId::get)) }) }
    /// Removes everything that comes next.
    pub fn queue_clear(&self) -> Option<Change> { change(unsafe { sys::sotto_queue_clear(self.raw()) }) }

    /// Switches to the [`Output`] with this id. "" stands for the one that the system chooses.
    pub fn use_output(&self, id: &str) -> Result<(), Problem> { check(unsafe { sys::sotto_use_output(self.raw(), given(id).as_ptr()) }) }
    /// Sets the volume from 0 to 1, as a slider shows it. It is stored for each output.
    pub fn set_volume(&self, volume: f32) { unsafe { sys::sotto_set_volume(self.raw(), volume) } }
    /// Mutes the output. This is stored for each output.
    pub fn set_muted(&self, muted: bool) { unsafe { sys::sotto_set_muted(self.raw(), muted.into()) } }
    /// The gain of ten bands in dB: 31, 62, 125, 250, 500 Hz, 1, 2, 4, 8 and 16 kHz.
    pub fn equaliser(&self) -> [f32; 10] { let mut db = [0.0; 10]; unsafe { sys::sotto_get_equaliser(self.raw(), db.as_mut_ptr()) }; db }
    /// Sets the gain of the ten bands, from -12 to 12 dB. When all are 0 the equaliser is off and does not touch the samples.
    pub fn set_equaliser(&self, db: [f32; 10]) { unsafe { sys::sotto_set_equaliser(self.raw(), db.as_ptr()) } }
    /// The sound settings, which apply to all outputs.
    pub fn sound(&self) -> Sound { Sound::new(self.filled(|s, out| unsafe { sys::sotto_get_sound(s, out) })) }
    /// Changes the sound settings.
    pub fn set_sound(&self, sound: Sound) { unsafe { sys::sotto_set_sound(self.raw(), &sound.raw()) } }
    /// How DSD files are sent to an output. "" is the output that the system chooses now.
    pub fn dsd(&self, output: &str) -> Dsd { if unsafe { sys::sotto_get_dsd(self.raw(), given(output).as_ptr()) } == sys::SOTTO_DSD_DOP { Dsd::Dop } else { Dsd::Convert } }
    /// Chooses how DSD files are sent to an output. The setting is stored for each output.
    ///
    /// Fails with `NOT_SUPPORTED` where [`Dsd::Dop`] cannot work: on an output without [`can_direct`](Output::can_direct), and on every system but Linux.
    /// Fails with `NOT_FOUND` when there is no such output now.
    pub fn set_dsd(&self, output: &str, how: Dsd) -> Result<(), Problem> {
        let how = match how { Dsd::Convert => sys::SOTTO_DSD_CONVERT, Dsd::Dop => sys::SOTTO_DSD_DOP };
        check(unsafe { sys::sotto_set_dsd(self.raw(), given(output).as_ptr(), how) })
    }
    /// Tells the library whether the current connection is metered.
    pub fn set_metered(&self, metered: bool) { unsafe { sys::sotto_set_metered(self.raw(), metered.into()) } }
    /// What happens to the sound between the file and the speaker.
    pub fn path(&self) -> SoundPath { SoundPath::new(self.filled(|s, out| unsafe { sys::sotto_get_path(s, out) })) }

    /// A cover for a square of `side` physical pixels. Call it while drawing. After `Pending`, ask again at [`Event::Picture`].
    ///
    /// You can keep the texture you make of it, under the id and the side. The id stays the same when the picture changes: at [`Event::Covers`], drop all
    /// textures and looks of that cover, or of all covers when the event has no id, and ask again.
    pub fn cover(&self, cover: CoverId, side: u32) -> Answer<Picture> {
        let mut answer = 0;
        let raw = self.filled(|s, out| answer = unsafe { sys::sotto_get_cover(s, cover.get(), side, out) });
        answered(answer, || Picture::new(raw))
    }
    /// The colours of a page with this cover. `None` gives neutral colours, which are always ready.
    pub fn look(&self, cover: Option<CoverId>, light: bool) -> Answer<Box<Look>> {
        let mut look = Box::<Look>::new_uninit();
        let answer = unsafe { sys::sotto_get_look(self.raw(), cover.map_or(0, CoverId::get), light.into(), look.as_mut_ptr().cast()) };
        answered(answer, || unsafe { look.assume_init() })
    }
}

/// A struct of the C library for which all zeros are a valid value.
/// # Safety
/// The type must really allow that.
pub(crate) unsafe trait Plain {}
macro_rules! plain { ($($name:ident)*) => { $(
    // SAFETY: it holds only numbers and pointers.
    unsafe impl Plain for sys::$name {}
)* } }
plain!(sotto_source sotto_sign_in_state sotto_output sotto_lyrics sotto_scan_state sotto_download_state sotto_player sotto_sound sotto_path sotto_picture);

/// The parts of `text` that a search for `query` matches, as ranges of bytes, for showing them in bold. Returns at most 64.
pub fn highlight(text: &str, query: &str) -> Vec<Range<usize>> {
    let mut pairs = [0u32; 128];
    // SAFETY: room for 64 pairs.
    let n = unsafe { sys::sotto_highlight(given(text).as_ptr(), given(query).as_ptr(), pairs.as_mut_ptr(), 64) }.min(64) as usize;
    pairs[..2 * n].chunks(2).map(|p| p[0] as usize..(p[0] + p[1]) as usize).collect()
}
