//! Measures what the safe layer costs. The raw functions and the crate do the same work in turns, and the fastest of 60 rounds counts.
//!
//! usage: cargo run --release --example cost -- MUSIC_FOLDER
use sotto::{AlbumId, Config, Event, Filter, Item, Library, Rows, Sort, TrackId, sys};
use std::ffi::CStr;
use std::hint::black_box;
use std::task::Poll;
use std::time::{Duration, Instant};

fn turns(name: &str, times: u32, mut raw: impl FnMut(), mut safe: impl FnMut()) {
    let mut best = [f64::MAX; 2];
    for _ in 0..60 {
        for (best, f) in best.iter_mut().zip([&mut raw as &mut dyn FnMut(), &mut safe]) {
            let t = Instant::now();
            for _ in 0..times { f() }
            *best = best.min(t.elapsed().as_nanos() as f64 / f64::from(times));
        }
    }
    println!("{name:<44} raw {:>9.0} ns  safe {:>9.0} ns  ratio {:.3}", best[0], best[1], best[1] / best[0]);
}

fn main() -> Result<(), Box<dyn std::error::Error>> {
    let music = std::env::args_os().nth(1).ok_or("usage: cost MUSIC_FOLDER")?;
    let data = std::env::temp_dir().join(format!("sotto-cost-{}", std::process::id()));
    let mut library = Library::open(Config { data_folder: data.clone(), silent: true, ..Config::default() })?;
    library.use_files()?;
    library.add_folder(music)?;
    while library.wait(Duration::from_secs(120)).ok_or("no scan")? != Event::Scan || library.scan_state().running {}
    let tracks = library.list::<TrackId>(Item::Everything, Sort::NAME, Filter::NONE, "");
    println!("{} tracks", tracks.len());
    // The same library, for the raw functions.
    let s = library.as_raw();
    let ids: Vec<u32> = tracks.iter().map(|t| t.get()).collect();

    for n in [1, 64, 1000] {
        let n = n.min(ids.len());
        let mut buffer: Vec<sys::sotto_track> = Vec::with_capacity(n);
        let mut rows = Rows::default();
        // SAFETY: there are n ids and room for n rows.
        turns(&format!("{n} rows into what is there"), 200_000 / n as u32, || unsafe { sys::sotto_get_tracks(s, ids.as_ptr(), n as u32, buffer.as_mut_ptr()); black_box(&buffer); },
            || { library.fill(&tracks[..n], &mut rows); black_box(&rows); });
    }
    let rows = library.rows(&tracks[..64]);
    let mut raw: Vec<sys::sotto_track> = Vec::with_capacity(64);
    // SAFETY: there is room for 64 rows, and the library fills all of them.
    unsafe { sys::sotto_get_tracks(s, ids.as_ptr(), 64, raw.as_mut_ptr()); raw.set_len(64); }
    turns("title and artist of 64 rows as text", 10_000, || for r in &raw {
        // SAFETY: the texts belong to the library, which is still open.
        black_box(unsafe { (CStr::from_ptr(r.title).to_bytes(), CStr::from_ptr(r.artist_name).to_bytes()) });
    },
        || for r in rows.iter().flatten() { black_box((r.title(), r.artist_name())); });
    // SAFETY: each list is freed once.
    turns("list of all tracks by name", 200, || unsafe { sys::sotto_free_list(black_box(sys::sotto_get_list(s, sys::SOTTO_TRACK, sys::SOTTO_EVERYTHING, 0, sys::SOTTO_SORT_NAME, 0, c"".as_ptr()))) },
        || drop(black_box(library.list::<TrackId>(Item::Everything, Sort::NAME, Filter::NONE, ""))));
    let album = library.row(library.list::<AlbumId>(Item::Everything, Sort::NAME, Filter::NONE, "")[0]).ok_or("no album")?;
    let cover = album.cover().ok_or("no cover")?;
    while library.cover(cover, 256).is_pending() { std::thread::sleep(Duration::from_millis(5)) }
    // SAFETY: a picture of zeros is valid, and each picture is freed once.
    turns("cover of 256 pixels that is there", 20_000, || unsafe {
        let mut p: sys::sotto_picture = std::mem::zeroed();
        sys::sotto_get_cover(s, cover.get(), 256, &mut p);
        black_box(&p);
        sys::sotto_free_picture(&mut p)
    }, || match library.cover(cover, 256) { Poll::Ready(Ok(p)) => drop(black_box(p)), _ => panic!("no picture") });
    drop(library);
    std::fs::remove_dir_all(data)?;
    Ok(())
}
