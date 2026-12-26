//! How the source is doing: whether its server answers, and whether its music is read for the first time.
use super::Music;
use gpui::{App, AppContext, Context, Entity, Global, Task};
use sotto::{AlbumId, Event, Filter, Item, Sort, Source, TrackId};
use std::time::Duration;

/// A short gap in the connection is nobody's business.
const PATIENCE: Duration = Duration::from_secs(5);
/// How long it waits before it asks a server again that did not answer.
const AGAIN: Duration = Duration::from_secs(30);
/// With this many albums, the pages are worth looking at while the rest is still being read.
const ENOUGH: usize = 12;

pub struct Health {
    /// The server has not answered for some time.
    offline: bool,
    waiting: Option<Task<()>>,
    /// A scan runs that began without any music.
    first: bool,
    scanning: bool,
    /// There is not a single track.
    empty: bool,
}

struct Handle(Entity<Health>);
impl Global for Handle {}

impl Health {
    pub fn init(cx: &mut App) {
        let health = cx.new(|cx| {
            cx.subscribe(&Music::entity(cx), |health: &mut Self, _, event, cx| {
                if matches!(event, Event::Scan | Event::Source | Event::Library) {
                    health.look(*event == Event::Source, cx);
                }
            })
            .detach();
            let mut health = Health { offline: false, waiting: None, first: false, scanning: false, empty: true };
            health.look(true, cx);
            health
        });
        cx.set_global(Handle(health));
    }

    pub fn entity(cx: &App) -> Entity<Health> {
        cx.global::<Handle>().0.clone()
    }

    pub fn offline(cx: &App) -> bool {
        cx.global::<Handle>().0.read(cx).offline
    }

    /// The music is read for the first time, and there is not much of it yet.
    pub fn first_scan(cx: &App) -> bool {
        cx.global::<Handle>().0.read(cx).first
    }

    /// The source has no music, as far as the last scan knows.
    pub fn empty(cx: &App) -> bool {
        cx.global::<Handle>().0.read(cx).empty
    }

    fn look(&mut self, new: bool, cx: &mut Context<Self>) {
        let library = Music::library(cx);
        let source = library.source();
        let lost = !matches!(source.source, Source::NONE | Source::LOCAL) && !source.connected;
        let running = library.scan_state().running;
        let albums = || library.list::<AlbumId>(Item::Everything, Sort::OWN, Filter::NONE, "").len();
        let first = match (running, new || !self.scanning) {
            (false, _) => false,
            (true, true) => albums() == 0,
            (true, false) => self.first && albums() < ENOUGH,
        };
        let before = (self.first, self.offline, self.empty);
        if !running {
            self.empty = library.list::<TrackId>(Item::Everything, Sort::OWN, Filter::NONE, "").is_empty();
        }
        (self.scanning, self.first) = (running, first);
        if new || !lost {
            (self.offline, self.waiting) = (false, None);
        }
        if lost && !self.offline && self.waiting.is_none() {
            self.waiting = Some(cx.spawn(async move |this, cx| {
                cx.background_executor().timer(PATIENCE).await;
                let _ = this.update(cx, |health, cx| {
                    health.offline = true;
                    cx.notify();
                });
                // This ends as soon as the server answers, because then the task is dropped.
                loop {
                    cx.background_executor().timer(AGAIN).await;
                    if this.update(cx, |_, cx| Music::library(cx).scan(false)).is_err() {
                        break;
                    }
                }
            }));
        }
        if before != (self.first, self.offline, self.empty) {
            cx.notify();
        }
    }
}
