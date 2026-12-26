//! Tests of the Rust side under Miri, which finds undefined behaviour but cannot run C.
//!
//! So this file contains a small stand-in for the C library. It keeps the promises of sotto.h and no more: texts are really freed when the event
//! SOTTO_EVENT_SOURCE is read, and `wake` is called on other threads.
//!
//! usage: cargo +nightly miri test --test miri
#![cfg(miri)]
#![allow(clippy::missing_safety_doc, clippy::undocumented_unsafe_blocks)]
use ::sotto::sys::*;
use std::collections::VecDeque;
use std::ffi::{CStr, CString, c_char, c_void};
use std::ptr::{null, null_mut};
use std::sync::Mutex;

struct Fake { host: sotto_host, state: Mutex<State> }
#[derive(Default)]
struct State { events: VecDeque<sotto_event>, texts: Vec<CString>, titles: Vec<*const c_char>, lines: Vec<Vec<*const c_char>>, bells: Vec<std::thread::JoinHandle<()>>, rung: bool }
struct Address(sotto_host);
unsafe impl Send for Address {}
unsafe fn of<'a>(s: *mut sotto) -> &'a Fake { unsafe { &*s.cast::<Fake>() } }
impl State {
    fn text(&mut self, text: &str) -> *const c_char { self.texts.push(CString::new(text).unwrap()); self.texts.last().unwrap().as_ptr() }
}
impl Fake {
    fn say(&self, kind: i32, id: u32) {
        let mut state = self.state.lock().unwrap();
        state.events.push_back(sotto_event { r#type: kind, problem: 0, kind: SOTTO_TRACK, id });
        if std::mem::replace(&mut state.rung, true) { return }
        let host = Address(self.host);
        state.bells.push(std::thread::spawn(move || { let host = host; unsafe { host.0.wake.unwrap()(host.0.user) } }));
    }
}
#[unsafe(no_mangle)]
extern "C" fn sotto_layout() -> u32 { SOTTO_LAYOUT }
#[unsafe(no_mangle)]
unsafe extern "C" fn sotto_open(config: *const sotto_config, out: *mut *mut sotto) -> i32 {
    let c = unsafe { &*config };
    assert!(c.layout == SOTTO_LAYOUT && unsafe { CStr::from_ptr(c.data_folder) }.to_bytes() == b"/data");
    let fake = Fake { host: unsafe { *c.host }, state: Mutex::default() };
    if let Some(get) = fake.host.secret_get {
        let mut value = [0u8; 4];
        // The value is cut to the size of the buffer, but its full length is returned.
        assert_eq!((unsafe { get(fake.host.user, c"key".as_ptr(), value.as_mut_ptr().cast(), 4) }, &value), (6, b"secr"));
        unsafe { fake.host.secret_set.unwrap()(fake.host.user, c"key".as_ptr(), null()) }
        assert_eq!(unsafe { get(fake.host.user, c"key".as_ptr(), value.as_mut_ptr().cast(), 4) }, -1);
    }
    unsafe { *out = Box::into_raw(Box::new(fake)).cast() }
    0
}
#[unsafe(no_mangle)]
unsafe extern "C" fn sotto_close(s: *mut sotto) {
    let fake = unsafe { Box::from_raw(s.cast::<Fake>()) };
    let bells = std::mem::take(&mut fake.state.lock().unwrap().bells);
    for bell in bells { bell.join().unwrap() }
}
#[unsafe(no_mangle)]
unsafe extern "C" fn sotto_next_event(s: *mut sotto, out: *mut sotto_event) -> i32 {
    let mut state = unsafe { of(s) }.state.lock().unwrap();
    let Some(event) = state.events.pop_front() else { state.rung = false; return 0 };
    if event.r#type == SOTTO_EVENT_SOURCE { state.texts.clear(); state.titles.clear(); state.lines.clear(); }
    unsafe { *out = event }
    1
}
fn list(ids: &[u32], kinds: &[u8]) -> *mut sotto_list {
    let kinds: *mut u8 = if kinds.is_empty() { null_mut() } else { Box::into_raw(kinds.to_vec().into_boxed_slice()).cast() };
    Box::into_raw(Box::new(sotto_list { kind: if kinds.is_null() { SOTTO_TRACK } else { SOTTO_MIXED }, count: ids.len() as u32, ids: Box::into_raw(ids.to_vec().into_boxed_slice()).cast(), kinds }))
}
unsafe fn drop_slice<T>(at: *const T, count: u32) { if !at.is_null() { drop(unsafe { Box::from_raw(std::ptr::slice_from_raw_parts_mut(at.cast_mut(), count as usize)) }) } }
#[unsafe(no_mangle)]
unsafe extern "C" fn sotto_get_list(_: *mut sotto, what: u32, of: u32, _: u32, _: u32, _: u32, find: *const c_char) -> *mut sotto_list {
    assert!(what == SOTTO_TRACK && of == SOTTO_EVERYTHING);
    if unsafe { CStr::from_ptr(find) }.is_empty() { list(&[1, 2, 3], &[]) } else { list(&[], &[]) }
}
#[unsafe(no_mangle)]
unsafe extern "C" fn sotto_pins(_: *mut sotto) -> *mut sotto_list { list(&[5, 1990], &[SOTTO_ALBUM as u8, SOTTO_DECADE as u8]) }
#[unsafe(no_mangle)]
unsafe extern "C" fn sotto_free_list(l: *mut sotto_list) { let l = unsafe { Box::from_raw(l) }; unsafe { drop_slice(l.ids, l.count); drop_slice(l.kinds, l.count) } }
#[unsafe(no_mangle)]
unsafe extern "C" fn sotto_get_tracks(s: *mut sotto, ids: *const u32, count: u32, out: *mut sotto_track) -> u32 {
    let mut state = unsafe { of(s) }.state.lock().unwrap();
    if state.titles.is_empty() { for title in ["Älpha", "Beta", "Gamma"] { let t = state.text(title); state.titles.push(t) } }
    for i in 0..count as usize {
        let id = unsafe { *ids.add(i) };
        let mut row: sotto_track = unsafe { std::mem::zeroed() };
        (row.title, row.artist_name, row.album_title) = (c"".as_ptr(), c"".as_ptr(), c"".as_ptr());
        if (1..=3).contains(&id) { row.id = id; row.title = state.titles[id as usize - 1]; row.liked = 1; }
        unsafe { out.add(i).write(row) }
    }
    count
}
#[unsafe(no_mangle)]
unsafe extern "C" fn sotto_get_rows(s: *mut sotto, kinds: *const u8, ids: *const u32, count: u32, out: *mut sotto_row) -> u32 {
    let title = unsafe { of(s) }.state.lock().unwrap().text("row");
    for i in 0..count as usize { unsafe { out.add(i).write(sotto_row { kind: if *ids.add(i) == 9 { 0 } else { (*kinds.add(i)).into() }, id: *ids.add(i), cover: 0, count: 1, title, subtitle: c"".as_ptr(), played: 0 }) } }
    count
}
#[unsafe(no_mangle)]
unsafe extern "C" fn sotto_get_queue(_: *mut sotto) -> *mut sotto_queue {
    let (tracks, entries) = (vec![1u32, 2, 1].into_boxed_slice(), vec![7u32, 8, 9].into_boxed_slice());
    Box::into_raw(Box::new(sotto_queue { count: 3, current: 1, tracks: Box::into_raw(tracks).cast(), entries: Box::into_raw(entries).cast() }))
}
#[unsafe(no_mangle)]
unsafe extern "C" fn sotto_free_queue(q: *mut sotto_queue) { let q = unsafe { Box::from_raw(q) }; unsafe { drop_slice(q.tracks, 3); drop_slice(q.entries, 3) } }
#[unsafe(no_mangle)]
unsafe extern "C" fn sotto_search(_: *mut sotto, _: *const c_char, _: u32) -> *mut sotto_results {
    let part = |ids: &[u32]| { let l = list(ids, &[]); *unsafe { Box::from_raw(l) } };
    let numbers = |all: &[u32]| Box::into_raw(all.to_vec().into_boxed_slice()).cast();
    Box::into_raw(Box::new(sotto_results { best_kind: SOTTO_ALBUM, best: 4, tracks: part(&[3]), albums: part(&[4, 5]), artists: part(&[]), playlists: part(&[]), lyrics: part(&[1, 2]), lines: numbers(&[12, 3]), times: numbers(&[1500, u32::MAX]), matches: numbers(&[]),
        texts: Box::into_raw(vec![c"a line".as_ptr(), c"another".as_ptr()].into_boxed_slice()).cast() }))
}
#[unsafe(no_mangle)]
unsafe extern "C" fn sotto_free_results(r: *mut sotto_results) {
    let r = unsafe { Box::from_raw(r) };
    for l in [r.tracks, r.albums, r.artists, r.playlists, r.lyrics] { unsafe { drop_slice(l.ids, l.count) } }
    unsafe { drop_slice(r.lines, 2); drop_slice(r.times, 2); drop_slice(r.texts, 2); drop_slice(r.matches, 0) }
}
#[unsafe(no_mangle)]
unsafe extern "C" fn sotto_get_cover(s: *mut sotto, cover: u32, side: u32, out: *mut sotto_picture) -> i32 {
    if cover == 1 { unsafe { of(s) }.say(SOTTO_EVENT_PICTURE, 1); return SOTTO_WAIT }
    if cover == 2 { return SOTTO_NOT_FOUND }
    let pixels: *mut u8 = Box::into_raw(vec![255u8; (side * side * 4) as usize].into_boxed_slice()).cast();
    unsafe { *out = sotto_picture { width: side, height: side, rgba: pixels, held: pixels.cast::<c_void>() } }
    1
}
#[unsafe(no_mangle)]
unsafe extern "C" fn sotto_free_picture(p: *mut sotto_picture) { unsafe { drop_slice((*p).held.cast::<u8>(), (*p).width * (*p).height * 4); *p = std::mem::zeroed() } }
#[unsafe(no_mangle)]
unsafe extern "C" fn sotto_get_look(_: *mut sotto, cover: u32, _: i32, out: *mut sotto_look) -> i32 { if cover != 0 { return 0 } unsafe { out.write_bytes(1, 1) } 1 }
#[unsafe(no_mangle)]
unsafe extern "C" fn sotto_get_lyrics(s: *mut sotto, track: u32, out: *mut sotto_lyrics) -> i32 {
    if track != 1 { return SOTTO_NOT_FOUND }
    let mut state = unsafe { of(s) }.state.lock().unwrap();
    let lines = vec![state.text("one"), state.text("two")];
    state.lines.push(lines);
    let lines = state.lines.last().unwrap().as_ptr();
    unsafe { *out = sotto_lyrics { count: 2, timed: 0, times: null(), lines } }
    1
}
#[unsafe(no_mangle)]
unsafe extern "C" fn sotto_new_playlist(s: *mut sotto, _: *const c_char) -> u32 { unsafe { of(s) }.say(SOTTO_EVENT_PLAYLISTS, 6); 6 }
#[unsafe(no_mangle)]
unsafe extern "C" fn sotto_use_files(s: *mut sotto) -> i32 { unsafe { of(s) }.say(SOTTO_EVENT_SOURCE, 0); 0 }
#[unsafe(no_mangle)]
unsafe extern "C" fn sotto_problem_text(_: i32) -> *const c_char { c"a problem".as_ptr() }
#[unsafe(no_mangle)]
unsafe extern "C" fn sotto_highlight(_: *const c_char, _: *const c_char, pairs: *mut u32, most: u32) -> u32 { for i in 0..2 * most as usize { unsafe { *pairs.add(i) = i as u32 } } most }

// ---- The tests ----
use ::sotto::*;
use std::sync::Arc;
use std::sync::atomic::{AtomicU32, Ordering::Relaxed};
use std::task::{Context, Poll, Wake, Waker};
use std::time::Duration;

struct Keys(Mutex<Option<String>>, Option<Told>);
struct Told(std::sync::mpsc::Sender<()>);
impl Drop for Told { fn drop(&mut self) { let _ = self.0.send(()); } }
impl Secrets for Keys {
    fn get(&self, _: &str) -> Option<String> { self.0.lock().unwrap().clone() }
    fn set(&self, _: &str, value: Option<&str>) { *self.0.lock().unwrap() = value.map(String::from) }
}
fn open() -> Library { open_and_tell(None) }
fn open_and_tell(closed: Option<Told>) -> Library { Library::open(Config { data_folder: "/data".into(), secrets: Some(Box::new(Keys(Mutex::new(Some("secret".into())), closed))), ..Config::default() }).unwrap() }

#[test]
fn rows_and_lists() {
    let library = open();
    let ids = library.list::<TrackId>(Item::Everything, Sort::NAME, Filter::NONE, "");
    assert!(ids.len() == 3 && library.list::<TrackId>(Item::Everything, Sort::NAME, Filter::NONE, "x").is_empty());
    let mut rows = library.rows(&ids);
    assert_eq!(rows.iter().flatten().map(|t| t.title()).collect::<Vec<_>>(), ["Älpha", "Beta", "Gamma"]);
    library.fill(&[TrackId::new(9).unwrap(), ids[1]], &mut rows);
    assert!(rows.get(0).is_none() && rows.get(1).unwrap().liked() && rows.get(2).is_none() && rows.len() == 2);
    let title = library.row(ids[0]).unwrap().title(); // the title outlives its row
    std::thread::scope(|s| { s.spawn(|| assert_eq!((title, rows.get(1).unwrap().title()), ("Älpha", "Beta"))); });
    assert_eq!(library.pins().iter().collect::<Vec<_>>(), [Item::Album(AlbumId::new(5).unwrap()), Item::Decade(DecadeId::new(1990).unwrap())]);
    let mixed = library.mixed(&[Item::Track(ids[0]), Item::Album(AlbumId::new(9).unwrap())]);
    assert!(mixed[0].unwrap().title() == "row" && mixed[1].is_none());
    let (queue, found) = (library.queue(), library.search("x", 0));
    drop(library);
    assert_eq!((queue.tracks()[2].get(), queue.entries()[2].get(), queue.current()), (1, 9, Some(1)));
    assert_eq!((found.best().is_some(), found.tracks().len(), found.albums().len(), found.artists().len(), found.lines(), found.matches().len()), (true, 1, 2, 0, &[12, 3][..], 0));
    assert_eq!(found.found_lines().collect::<Vec<_>>(), [("a line", Some(1500)), ("another", None)]);
    std::thread::spawn(move || drop((queue, found, ids))).join().unwrap();
}
#[test]
fn pictures_and_problems() {
    let mut library = open();
    let cover = |n| CoverId::new(n).unwrap();
    assert!(library.cover(cover(1), 8).is_pending());
    assert_eq!(library.wait(Duration::from_secs(5)), Some(Event::Picture(Some(cover(1)))));
    assert!(matches!(library.cover(cover(2), 8), Poll::Ready(Err(Problem::NOT_FOUND))));
    let Poll::Ready(Ok(picture)) = library.cover(cover(3), 8) else { panic!() };
    assert!(matches!(library.look(None, true), Poll::Ready(Ok(l)) if l.fill() == 0x0101_0101 && l.backdrop()[36863] == 1) && library.look(Some(cover(1)), true).is_pending());
    drop(library);
    assert_eq!(picture.rgba().iter().filter(|&&b| b == 255).count(), 256);
    assert_eq!((highlight("a", "b").len(), Problem::SERVER.to_string()), (64, "a problem".to_string()));
}
#[test]
fn texts_end_with_the_source() {
    let mut library = open();
    for _ in 0..3 {
        let id = library.list::<TrackId>(Item::Everything, Sort::NAME, Filter::NONE, "")[2];
        assert_eq!(library.row(id).unwrap().title(), "Gamma");
        library.use_files().unwrap();
        assert_eq!(library.row(id).unwrap().title(), "Gamma"); // the texts are valid until the event is read
        assert_eq!(library.wait(Duration::from_secs(5)), Some(Event::Source));
    }
}
struct Count(AtomicU32, std::thread::Thread);
impl Wake for Count { fn wake(self: Arc<Self>) { self.0.fetch_add(1, Relaxed); self.1.unpark() } }
#[test]
fn the_bell() { // run it with -Zmiri-many-seeds to try many orders of the threads
    let mut library = open();
    let (sotto, waker) = (library.sotto(), Waker::from(Arc::new(Count(AtomicU32::new(0), std::thread::current()))));
    let other = std::thread::spawn(move || for _ in 0..4 { sotto.new_playlist("x"); std::thread::yield_now(); });
    let mut cx = Context::from_waker(&waker);
    for n in 0..4 {
        if n == 2 { assert!(library.wait(Duration::from_secs(100)).is_some()); continue }
        while library.poll_event(&mut cx).is_pending() { std::thread::park_timeout(Duration::from_secs(100)); }
    }
    assert!(library.poll_event(&mut cx).is_pending());
    other.join().unwrap();
}
struct Task(Mutex<Option<(Library, Told)>>);
impl Wake for Task { fn wake(self: Arc<Self>) { drop(self.0.lock().unwrap().take()) } }
#[test]
fn dropped_by_its_own_bell() { // the library must be closed on another thread, and the host dropped after that
    let ((says, gone), (closes, closed)) = (std::sync::mpsc::channel(), std::sync::mpsc::channel());
    let (mut library, task) = (open_and_tell(Some(Told(closes))), Arc::new(Task(Mutex::new(None))));
    let sotto = library.sotto();
    assert!(library.poll_event(&mut Context::from_waker(&Waker::from(task.clone()))).is_pending());
    *task.0.lock().unwrap() = Some((library, Told(says)));
    drop(task);
    sotto.new_playlist("x");
    drop(sotto);
    gone.recv_timeout(Duration::from_secs(100)).unwrap();
    closed.recv_timeout(Duration::from_secs(100)).unwrap();
}
#[test]
fn lyrics() {
    let library = open();
    let Poll::Ready(Ok(lyrics)) = library.lyrics(TrackId::new(1).unwrap()) else { panic!() };
    let lines = lyrics.lines();
    assert!(lyrics.times().is_none() && lines.len() == 2 && lines.eq(["one", "two"]));
    assert!(matches!(library.lyrics(TrackId::new(2).unwrap()), Poll::Ready(Err(Problem::NOT_FOUND))));
}
