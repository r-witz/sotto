//! Scans a folder, then lists albums, searches and plays a track in the terminal. It makes no sound, because it opens the library with `silent`.
//!
//! usage: cargo run --example terminal -- DATA_FOLDER MUSIC_FOLDER [WORDS]
use sotto::{AlbumId, Config, Event, Filter, Item, Library, Sort};
use std::time::Duration;

fn main() -> Result<(), Box<dyn std::error::Error>> {
    let mut args = std::env::args_os().skip(1);
    let (Some(data), Some(music)) = (args.next(), args.next()) else { return Err("usage: terminal DATA_FOLDER MUSIC_FOLDER [WORDS]".into()) };
    let words = args.next().and_then(|w| w.into_string().ok()).unwrap_or_default();

    let mut library = Library::open(Config { data_folder: data.into(), silent: true, ..Config::default() })?;
    library.use_files()?;
    library.add_folder(music)?;
    while let Some(event) = library.wait(Duration::from_secs(60)) {
        if event == Event::Scan && !library.scan_state().running { break }
    }
    println!("{:?}", library.scan_state());

    let albums = library.list::<AlbumId>(Item::Everything, Sort::NAME, Filter::NONE, "");
    println!("\n{} albums", albums.len());
    for album in library.rows(&albums[..albums.len().min(10)]).iter().flatten() { println!("  {} – {} ({}), {} tracks", album.artist_name(), album.title(), album.year(), album.tracks()) }

    let found = library.search(&words, 10);
    println!("\n{:?} finds {} tracks", words, found.tracks().len());
    for track in library.rows(found.tracks()).iter().flatten() { println!("  {} – {} [{}]", track.artist_name(), track.title(), track.format().codec) }

    if found.tracks().is_empty() { return Ok(()) }
    library.play_tracks(found.tracks(), Some(0), false, None)?;
    println!();
    while let Some(event) = library.wait(Duration::from_secs(5)) {
        match event {
            Event::Track(Some(id)) => if let Some(track) = library.row(id) { println!("plays {} for {} s", track.title(), track.length() / 1000) },
            Event::Player if library.player().playing => println!("at {:.1} s, {:?}", library.player().position_now() / 1000.0, library.path().steps),
            Event::Problem(problem, item) => println!("{problem}: {item:?}"),
            _ => {}
        }
        if library.player().position_now() > 2000.0 { break }
    }
    Ok(())
}
