//! The state layer: the one place that talks to the music library.
//!
//! Views read from [`Music`], call its actions, and subscribe to its events. They never ask the library in a loop.
mod baked;
mod covers;
mod health;
mod quality;
mod readable;
mod thing;

pub use baked::{Bake, FADE};
pub use covers::{Covers, image};
pub use health::Health;
pub use quality::{output_name, output_words, quality, quality_long, steps, verdict};
pub use readable::Names;
pub use thing::Thing;

use gpui::{App, AppContext, Context, Entity, EventEmitter, Global, SharedString, Task};
use sotto::{AlbumId, ArtistId, Config, CoverId, Event, Library, Player, Problem, Repeat, Sotto, TrackId};
use std::future::poll_fn;
use std::rc::Rc;
use std::task::Poll;

/// The music library and what plays now.
pub struct Music {
    library: Library,
    player: Player,
    playing: Option<Playing>,
    covers: Rc<Covers>,
    _events: Task<()>,
}

/// The track of the player, with everything that the player bar shows.
#[derive(Clone, PartialEq, Debug)]
pub struct Playing {
    pub track: TrackId,
    pub album: Option<AlbumId>,
    pub artist: Option<ArtistId>,
    pub cover: Option<CoverId>,
    pub title: SharedString,
    pub artist_name: SharedString,
    pub liked: bool,
}

struct Handle(Entity<Music>);
impl Global for Handle {}

impl EventEmitter<Event> for Music {}

impl Music {
    /// Opens the library. It is there before the window is, so that the first frame already shows music.
    pub fn open(config: Config, cx: &mut App) -> Result<Entity<Music>, Problem> {
        let library = Library::open(config)?;
        let covers = Rc::new(Covers::new(library.sotto()));
        let music = cx.new(|cx| {
            let mut music = Music { player: library.player(), playing: None, covers, _events: Self::listen(cx), library };
            music.read_playing();
            music
        });
        cx.set_global(Handle(music.clone()));
        Ok(music)
    }

    pub fn entity(cx: &App) -> Entity<Music> {
        cx.global::<Handle>().0.clone()
    }

    /// The library, to read rows and lists from.
    pub fn library(cx: &App) -> &Library {
        &cx.global::<Handle>().0.read(cx).library
    }

    /// The part of the library that changes things.
    pub fn sotto(cx: &App) -> Sotto {
        Self::library(cx).sotto()
    }

    pub fn covers(cx: &App) -> Rc<Covers> {
        cx.global::<Handle>().0.read(cx).covers.clone()
    }

    pub fn player(cx: &App) -> Player {
        cx.global::<Handle>().0.read(cx).player
    }

    pub fn playing(cx: &App) -> Option<&Playing> {
        cx.global::<Handle>().0.read(cx).playing.as_ref()
    }

    /// Waits for events of the library. It sleeps until there is one.
    fn listen(cx: &mut Context<Music>) -> Task<()> {
        cx.spawn(async move |this, cx| {
            loop {
                let next = poll_fn(|task| match this.update(cx, |music, _| music.library.poll_event(task)) {
                    Ok(Poll::Ready(event)) => Poll::Ready(Some(event)),
                    Ok(Poll::Pending) => Poll::Pending,
                    Err(_) => Poll::Ready(None),
                });
                let Some(event) = next.await else { return };
                if this.update(cx, |music, cx| music.receive(event, cx)).is_err() {
                    return;
                }
            }
        })
    }

    fn receive(&mut self, event: Event, cx: &mut Context<Music>) {
        match event {
            Event::Player | Event::Queue => self.read_player(),
            Event::Track(_) => {
                self.read_player();
                self.read_playing();
            }
            Event::Likes(_) | Event::Library | Event::Source => self.read_playing(),
            Event::Picture(cover) => self.covers.arrived(cover, cx),
            Event::Covers(cover) => self.covers.changed(cover, cx),
            Event::Scan if self.library.source().connected => self.covers.server_answers(cx),
            _ => {}
        }
        cx.emit(event);
    }

    fn read_player(&mut self) {
        let before = self.player.track;
        self.player = self.library.player();
        if self.player.track != before {
            self.read_playing();
        }
    }

    fn read_playing(&mut self) {
        self.playing = self.player.track.and_then(|id| {
            let track = self.library.row(id)?;
            Some(Playing {
                track: id,
                album: track.album(),
                artist: track.artist(),
                cover: track.cover(),
                title: track.title().to_owned().into(),
                artist_name: track.artist_name().to_owned().into(),
                liked: track.liked(),
            })
        });
    }

    /// Plays or pauses.
    pub fn toggle(cx: &App) {
        let playing = Self::player(cx).playing;
        Self::library(cx).set_playing(!playing);
    }

    /// Off, the whole queue, this track, and off again.
    pub fn turn_repeat(cx: &App) {
        let next = match Self::player(cx).repeat {
            Repeat::OFF => Repeat::ALL,
            Repeat::ALL => Repeat::ONE,
            _ => Repeat::OFF,
        };
        Self::library(cx).set_repeat(next);
    }

    /// Moves within the track, by seconds.
    pub fn skip(seconds: f64, cx: &App) {
        let player = Self::player(cx);
        if player.track.is_some() {
            let to = (player.position_now() + seconds * 1000.).clamp(0., f64::from(player.length));
            Self::library(cx).seek(to as u32);
        }
    }

    /// Likes the track that plays, or takes the like back.
    pub fn like_playing(cx: &App) {
        if let Some(playing) = Self::playing(cx) {
            Self::library(cx).like(playing.track, !playing.liked);
        }
    }
}
