//! Tests of the crate together with the C library and real files.
//!
//! `MUSIC` names a folder made by bindings/web/test/music.mjs. Without it, the tests that need music print "not tested" and pass.
#![cfg(not(miri))]
#![allow(clippy::single_range_in_vec_init)]
use sotto::*;
use std::path::PathBuf;
use std::pin::Pin;
use std::sync::atomic::{AtomicU32, Ordering::Relaxed};
use std::sync::{Arc, Mutex, mpsc};
use std::task::{Context, Poll, Wake, Waker};
use std::time::{Duration, Instant};

fn music() -> Option<PathBuf> { let m = std::env::var_os("MUSIC").map(PathBuf::from); if m.is_none() { eprintln!("not tested: no MUSIC") } m }
struct Folder(PathBuf);
impl Drop for Folder { fn drop(&mut self) { let _ = std::fs::remove_dir_all(&self.0); } }
fn folder() -> Folder {
    static NEXT: AtomicU32 = AtomicU32::new(0);
    let at = std::env::temp_dir().join(format!("sotto-rust-{}-{}", std::process::id(), NEXT.fetch_add(1, Relaxed)));
    std::fs::create_dir_all(&at).unwrap();
    Folder(at)
}
fn open(at: &Folder) -> Library { Library::open(Config { data_folder: at.0.clone(), silent: true, threads: 2, ..Config::default() }).unwrap() }
fn until(library: &mut Library, mut done: impl FnMut(&mut Library, Option<Event>) -> bool) {
    let end = Instant::now() + Duration::from_secs(60);
    if done(library, None) { return }
    while Instant::now() < end { let event = library.wait(Duration::from_millis(200)); if done(library, event) { return } }
    panic!("took too long");
}
fn scanned(at: &Folder, music: &PathBuf) -> Library {
    let mut library = open(at);
    library.use_files().unwrap();
    library.add_folder(music).unwrap();
    until(&mut library, |l, e| e == Some(Event::Scan) && !l.scan_state().running && l.scan_state().added > 0);
    library
}
fn all(library: &Library) -> List<TrackId> { library.list(Item::Everything, Sort::NAME, Filter::NONE, "") }

#[test]
fn everything_is_send_and_sync() {
    fn ok<T: Send + Sync>() {}
    ok::<Sotto>(); ok::<Library>(); ok::<List<TrackId>>(); ok::<Mixed>(); ok::<Results>(); ok::<Queue>(); ok::<Picture>(); ok::<Look>(); ok::<Track>(); ok::<Rows<AlbumId>>(); ok::<Lyrics>(); ok::<Output>();
    assert_eq!(size_of::<Option<TrackId>>(), 4);
}

#[test]
fn open_twice_and_nowhere() {
    let at = folder();
    let first = open(&at);
    assert_eq!(Library::open(Config { data_folder: at.0.clone(), silent: true, ..Config::default() }).err(), Some(Problem::IN_USE));
    let other = first.sotto();
    drop(first);
    assert_eq!(Library::open(Config { data_folder: at.0.clone(), silent: true, ..Config::default() }).err(), Some(Problem::IN_USE), "a clone keeps it open");
    drop(other);
    drop(open(&at));
    assert!(Library::open(Config { data_folder: "/proc/no/such".into(), silent: true, ..Config::default() }).is_err());
    assert_eq!(format!("{:?} {:?}", Problem::IN_USE, Problem::NOT_FOUND), "IN_USE NOT_FOUND");
}

#[test]
fn empty_and_wrong() {
    let at = folder();
    let mut library = open(&at);
    assert!(all(&library).is_empty() && library.search("anything", 0).tracks().is_empty() && library.queue().current().is_none() && library.pins().is_empty());
    let nobody = TrackId::new(u32::MAX).unwrap();
    assert!(library.row(nobody).is_none() && library.track_path(nobody).is_none());
    assert_eq!(library.rows(&[nobody, nobody]).iter().flatten().count(), 0);
    assert!(library.mixed(&[Item::Track(nobody), Item::Everything])[0].is_none());
    assert!(library.play(nobody, Some(0), false).is_err());
    assert!(library.undo(Change::new(77).unwrap()).is_err());
    library.set_note("a\0b", "c\0d"); // a C string ends at a zero byte, so these are left out
    assert_eq!(library.note("ab"), "cd");
    library.set_note("music", "\u{1f3b5} é");
    assert_eq!(library.note("music"), "\u{1f3b5} é");
    assert!(library.wait(Duration::ZERO).is_none_or(|_| true));
    assert_eq!(highlight("Élan vital", "elan"), vec![std::ops::Range { start: 0, end: 5 }]);
    assert_eq!(highlight("", ""), []);
    let look = library.look(None, false);
    assert!(matches!(look, Poll::Ready(Ok(l)) if l.backdrop().len() == 96 * 96 * 4 && l.opacity() > 0.0));
}

#[test]
fn list_search_change() {
    let Some(music) = music() else { return };
    let at = folder();
    let mut library = scanned(&at, &music);
    let tracks = all(&library);
    assert_eq!(tracks.len(), library.scan_state().added as usize);
    let rows = library.rows(&tracks);
    assert!(rows.iter().all(|r| r.is_some_and(|t| !t.title().is_empty() && t.length() > 0 && t.format().codec == Codec::FLAC && t.album().is_some())));
    assert_eq!(rows.get(tracks.len()).map(|t| t.title()), None);
    let first = rows.get(0).unwrap();
    assert!(library.track_path(tracks[0]).unwrap().starts_with(&music) && format!("{first:?}").contains(first.title()));
    assert!(library.search(first.title(), 0).tracks().iter().any(|&id| library.row(id).unwrap().title() == first.title()));
    let found = library.search("a", 0);
    assert!(found.found_lines().len() == found.lyrics().len() && found.matches().len() == found.playlists().len());
    let album = library.row(first.album().unwrap()).unwrap();
    assert_eq!(library.list::<TrackId>(first.album().unwrap(), Sort::OWN, Filter::NONE, "").len(), album.tracks() as usize);
    assert_eq!(library.length_of(&library.list(first.album().unwrap(), Sort::OWN, Filter::NONE, "")), album.length());
    let named = library.list::<TrackId>(Item::Everything, Sort::NAME, Filter::NONE, "");
    let marks = library.marks(&named, Sort::NAME);
    assert_eq!((marks[0].index, char::from_u32(marks[0].value)), (0, library.row(named[0]).unwrap().title().chars().next()));
    assert!(library.marks(&named, Sort::OWN).is_empty());
    assert_eq!(library.mixed(&[first.album().unwrap().into()])[0].unwrap().title(), album.title());
    assert_eq!(album.several_artists(), album.artist().is_none()); // every track of this music names an artist

    let mine = library.new_playlist("Mine").unwrap();
    library.playlist_add(mine, first.album().unwrap()).unwrap();
    let removed = library.playlist_remove(mine, 0..1).unwrap();
    assert_eq!(library.row(mine).unwrap().tracks() + 1, album.tracks());
    library.undo(removed).unwrap();
    assert_eq!(library.row(mine).unwrap().tracks(), album.tracks());
    assert!(library.row(mine).unwrap().covers().count() >= 1);
    library.like(tracks[0], true);
    assert_eq!(*library.list::<TrackId>(PlaylistId::LIKED, Sort::OWN, Filter::NONE, ""), [tracks[0]]);
    library.pin(mine, true).unwrap();
    assert_eq!(library.pins().iter().collect::<Vec<_>>(), [Item::Playlist(mine)]);
    let order = library.home_order();
    library.set_home_order([order[3], order[1], order[2], (order[0].0, false)]);
    assert_eq!(library.home_order()[3], (order[0].0, false));

    // Lists, pictures and results can outlive the library.
    let (cover, results) = (album.cover().unwrap(), library.search("a", 0));
    let mut picture = None;
    until(&mut library, |l, _| match l.cover(cover, 64) { Poll::Ready(p) => { picture = Some(p.unwrap()); true } Poll::Pending => false });
    drop(library);
    let picture = picture.unwrap();
    assert_eq!((picture.width(), picture.height(), picture.rgba().len()), (64, 64, 64 * 64 * 4));
    assert!(picture.rgba().chunks(4).all(|p| p[3] == 255) && !tracks.is_empty());
    std::thread::spawn(move || drop((picture, tracks, results))).join().unwrap();

    let library = open(&at);
    assert_eq!(library.pins().get(0), Some(Item::Playlist(mine)), "saved");
}

#[test]
fn plays() {
    let Some(music) = music() else { return };
    let at = folder();
    let mut library = scanned(&at, &music);
    let tracks = all(&library);
    library.play_tracks(&tracks, Some(1), false, Some(Item::Everything)).unwrap();
    until(&mut library, |l, _| l.player().track == Some(tracks[1]) && l.player().position_now() > 100.0);
    let (a, t) = (library.player(), Instant::now());
    std::thread::sleep(Duration::from_millis(200));
    assert!((a.position_now() - a.position - t.elapsed().as_secs_f64() * 1000.0).abs() < 60.0 || a.position_now() == a.length as f64);
    let queue = library.queue();
    assert_eq!((queue.tracks().len(), queue.entries().len(), queue.current()), (tracks.len(), tracks.len(), Some(1)));
    library.queue_go(queue.entries()[2]);
    until(&mut library, |l, _| l.player().track == Some(tracks[2]));
    library.set_volume(0.5);
    library.set_equaliser([3.0; 10]);
    library.set_repeat(Repeat::ALL);
    library.set_sound(Sound { crossfade: 1000, ..library.sound() });
    assert_eq!((library.player().volume, library.equaliser(), library.player().repeat, library.sound().crossfade), (0.5, [3.0; 10], Repeat::ALL, 1000));
    until(&mut library, |l, _| l.path().steps.contains(Steps::VOLUME) && !l.path().exact); // the audio thread applies it a moment later
    assert!(library.output().is_some() || library.outputs().is_empty());
}

/// Right after shuffling, a long queue may be incomplete.
#[test]
fn long_queue() {
    let Some(music) = music() else { return };
    let at = folder();
    let mut library = scanned(&at, &music);
    let tracks: Vec<TrackId> = all(&library).iter().copied().cycle().take(20_000).collect();
    while library.next_event().is_some() {}
    library.play_tracks(&tracks, Some(7), true, None).unwrap();
    let early = library.queue();
    assert!(early.tracks().len() == 20_000 || early.tracks().len() - early.current().unwrap() >= 64);
    until(&mut library, |_, e| e == Some(Event::Queue));
    let whole = library.queue();
    assert_eq!((whole.tracks().len(), whole.tracks()[whole.current().unwrap()]), (20_000, tracks[7]));
    assert!(early.tracks() == &whole.tracks()[..early.tracks().len()] && early.entries() == &whole.entries()[..early.entries().len()]);
}

struct Count(AtomicU32, std::thread::Thread);
impl Wake for Count { fn wake(self: Arc<Self>) { self.0.fetch_add(1, Relaxed); self.1.unpark(); } }
#[test]
fn events_in_an_executor() {
    let at = folder();
    let mut library = open(&at);
    library.use_files().unwrap(); // without a source there are no playlists
    while library.wait(Duration::from_millis(300)).is_some() {}
    let count = Arc::new(Count(AtomicU32::new(0), std::thread::current()));
    let waker = Waker::from(count.clone());
    let sotto = library.sotto();
    for n in 0..100 {
        let mut future = Box::pin(library.event());
        let mut cx = Context::from_waker(&waker);
        if n % 10 == 0 { let _ = future.as_mut().poll(&mut cx); drop(future); future = Box::pin(library.event()); } // dropping a future loses no event
        let other = std::thread::spawn({ let sotto = sotto.clone(); move || sotto.new_playlist("x").unwrap() });
        let end = Instant::now() + Duration::from_secs(10);
        let event = loop {
            if let Poll::Ready(event) = future.as_mut().poll(&mut cx) { break event }
            assert!(Instant::now() < end, "the bell did not ring");
            std::thread::park_timeout(Duration::from_secs(1));
        };
        drop(future);
        let id = other.join().unwrap();
        assert!(matches!(event, Event::Playlists(_) | Event::Library | Event::Home), "{event:?} {id:?}");
        while library.wait(Duration::from_millis(5)).is_some() {}
    }
    assert!(count.0.load(Relaxed) > 0);
}
/// The last Library may be dropped on a thread of the library itself: an executor ends while a task waits for an event, the library then wakes that task,
/// and as nobody runs it any more, the task is dropped inside the wake-up.
#[test]
fn dropped_by_its_own_bell() {
    // wake() waits until the test has dropped its own reference to the task.
    struct Task { future: Mutex<Option<Pin<Box<dyn Future<Output = ()> + Send>>>>, ready: mpsc::Sender<Arc<Task>> }
    impl Wake for Task { fn wake(self: Arc<Self>) { std::thread::sleep(Duration::from_millis(100)); let to = self.ready.clone(); let _ = to.send(self); } }
    struct Says(mpsc::Sender<std::thread::ThreadId>);
    impl Drop for Says { fn drop(&mut self) { let _ = self.0.send(std::thread::current().id()); } }
    for _ in 0..5 {
        let at = folder();
        let mut library = open(&at);
        library.use_files().unwrap();
        while library.wait(Duration::from_millis(300)).is_some() {}
        library.new_playlist("saved").unwrap();
        while library.wait(Duration::from_millis(300)).is_some() {}
        let (sotto, (ready, woken), (says, gone)) = (library.sotto(), mpsc::channel(), mpsc::channel());
        let says = Says(says);
        let task = Arc::new(Task { ready, future: Mutex::new(Some(Box::pin(async move { let (_says, mut library) = (says, library); loop { library.event().await; } }))) });
        let waker = Waker::from(task.clone());
        assert!(task.future.lock().unwrap().as_mut().unwrap().as_mut().poll(&mut Context::from_waker(&waker)).is_pending());
        drop((waker, woken, task));
        // No server answers there, so a thread of the library reports the problem and wakes the task.
        sotto.sign_in(Source::NAVIDROME, "http://127.0.0.1:1", "nobody", "nothing").unwrap();
        drop(sotto);
        assert_ne!(gone.recv_timeout(Duration::from_secs(10)).unwrap(), std::thread::current().id(), "not dropped by the bell");
        let end = Instant::now() + Duration::from_secs(10);
        let library = loop {
            match Library::open(Config { data_folder: at.0.clone(), silent: true, ..Config::default() }) {
                Ok(library) => break library,
                Err(e) => assert!(e == Problem::IN_USE && Instant::now() < end, "{e:?}"),
            }
            std::thread::sleep(Duration::from_millis(20));
        };
        assert_eq!(library.list::<PlaylistId>(Item::Everything, Sort::NAME, Filter::NONE, "saved").len(), 1);
    }
}
#[test]
fn a_panic_does_not_go_through_c() {
    struct Bad;
    impl Wake for Bad { fn wake(self: Arc<Self>) { panic!("on purpose") } }
    struct Keys(Mutex<Vec<String>>);
    impl Secrets for Keys {
        fn get(&self, key: &str) -> Option<String> { self.0.lock().unwrap().push(key.into()); panic!("on purpose") }
        fn set(&self, _: &str, _: Option<&str>) { panic!("on purpose") }
    }
    let at = folder();
    let mut library = Library::open(Config { data_folder: at.0.clone(), silent: true, secrets: Some(Box::new(Keys(Mutex::default()))), ..Config::default() }).unwrap();
    library.use_files().unwrap();
    while library.wait(Duration::from_millis(300)).is_some() {}
    let waker = Waker::from(Arc::new(Bad));
    while library.poll_event(&mut Context::from_waker(&waker)).is_ready() {}
    library.new_playlist("rings the bell").unwrap();
    std::thread::sleep(Duration::from_millis(100));
    let _ = library.use_server(Source::NAVIDROME);
    assert!(library.wait(Duration::from_secs(5)).is_some());
}

/// A cover keeps its id when its file is replaced, and an event reports the change.
#[test]
fn covers_change() {
    let Some(music) = music() else { return };
    let (at, copy) = (folder(), folder());
    let mut found: Vec<PathBuf> = std::fs::read_dir(std::fs::read_dir(music).unwrap().next().unwrap().unwrap().path()).unwrap().map(|f| f.unwrap().path()).filter(|f| f.join("cover.jpg").exists()).collect();
    let (other, album) = (found.pop().unwrap(), found.pop().unwrap());
    for file in std::fs::read_dir(album).unwrap().map(|f| f.unwrap()) {
        let to = copy.0.join(file.file_name());
        std::fs::copy(file.path(), &to).unwrap();
        // An old date, because a scan reads files that are only seconds old once more.
        std::fs::File::options().write(true).open(to).unwrap().set_modified(std::time::SystemTime::now() - Duration::from_secs(3600)).unwrap();
    }
    let mut library = scanned(&at, &copy.0);
    let cover = library.row(library.list::<AlbumId>(Item::Everything, Sort::NAME, Filter::NONE, "")[0]).unwrap().cover().unwrap();
    let picture = |library: &mut Library| {
        let mut pixels = Vec::new();
        until(library, |l, _| match l.cover(cover, 32) { Poll::Ready(p) => { pixels = p.unwrap().rgba().to_vec(); true } Poll::Pending => false });
        pixels
    };
    let old = picture(&mut library);
    std::fs::copy(other.join("cover.jpg"), copy.0.join("cover.jpg")).unwrap();
    library.scan(false).unwrap();
    until(&mut library, |_, event| matches!(event, Some(Event::Covers(id)) if id.is_none_or(|id| id == cover)));
    assert_ne!(old, picture(&mut library));
}

/// The compiled C code becomes part of every program that uses it, so it must not contain the name or the home folder of whoever built it.
#[test]
fn nothing_says_who_built_it() {
    if std::env::var_os("SOTTO_CFLAGS").is_some() { return } // the address sanitizer stores the path of every source file
    let out = PathBuf::from(env!("OUT_DIR"));
    let private: Vec<String> = ["HOME", "USERPROFILE", "USER", "USERNAME"].iter().filter_map(|name| std::env::var(name).ok()).filter(|v| v.len() > 3 && v != "root").collect();
    for file in std::fs::read_dir(out).unwrap().map(|f| f.unwrap().path()).filter(|f| f.is_file()) {
        let bytes = std::fs::read(&file).unwrap();
        for word in &private { assert!(!bytes.windows(word.len()).any(|w| w == word.as_bytes()), "{word} is in {}", file.display()); }
    }
}

/// Calls everything from many threads at once. Run it with the thread sanitizer to check that Send and Sync are right. SECONDS sets how long it runs.
#[test]
fn from_all_threads() {
    let Some(music) = music() else { return };
    let at = folder();
    let mut library = scanned(&at, &music);
    let end = Instant::now() + Duration::from_secs(std::env::var("SECONDS").ok().and_then(|s| s.parse().ok()).unwrap_or(2));
    while Instant::now() < end {
        std::thread::scope(|s| for n in 0..6u32 {
            let library = &library;
            s.spawn(move || for i in 0..200u32 {
                let tracks = all(library);
                let id = tracks[(i * 7 + n) as usize % tracks.len()];
                match (i + n) % 10 {
                    0 => { library.like(id, i % 2 == 0); }
                    1 => { let _ = library.play_tracks(&tracks, Some(n), i % 2 == 0, None); }
                    2 => { assert!(library.rows(&tracks).iter().flatten().all(|t| !t.title().is_empty())) }
                    3 => { library.search("a", 5).tracks(); }
                    4 => { let p = library.new_playlist("p"); library.delete_playlist(p.unwrap()); }
                    5 => { if let Some(c) = library.row(id).and_then(|t| t.cover()) { let _ = library.cover(c, 32 + n); } }
                    6 => { library.next(); library.seek(i); library.queue(); }
                    7 => { let _ = library.scan(false); library.scan_state(); }
                    8 => { library.set_note("n", "v"); library.note("n"); library.source(); library.outputs(); }
                    _ => { library.set_volume(n as f32 / 6.0); library.player(); library.path(); library.pins(); library.recent(5); }
                }
            });
        });
        while library.next_event().is_some() {}
    }
}

#[test]
fn dsd() {
    let at = folder();
    let library = open(&at); // silent, so it does not look for outputs
    assert_eq!((library.dsd(""), library.set_dsd("", Dsd::Convert), library.dsd("no such output")), (Dsd::Convert, Ok(()), Dsd::Convert));
    assert_eq!(library.set_dsd("no such output", Dsd::Dop), Err(if cfg!(windows) { Problem::NOT_SUPPORTED } else { Problem::NOT_FOUND }));
    drop(library);
    // Listing the outputs asks every sound card what it supports. So this part runs only where there is no card, only a sound server without
    // a real output.
    if std::env::var_os("NO_SOUND_CARD").is_none() { return eprintln!("not tested: an output that cannot take DSD (NO_SOUND_CARD)") }
    let mut library = Library::open(Config { data_folder: at.0.clone(), ..Config::default() }).unwrap();
    until(&mut library, |l, _| l.outputs().len() > 1); // the first entry is "", which stands for the one that the system chooses
    let outputs: Vec<_> = library.outputs().iter().map(|o| (o.id().to_owned(), o.can_direct())).collect();
    assert!(outputs.iter().all(|(_, can_direct)| !can_direct), "there is a sound card");
    for (id, _) in &outputs { assert_eq!((library.set_dsd(id, Dsd::Dop), library.dsd(id)), (Err(Problem::NOT_SUPPORTED), Dsd::Convert)) }
}
